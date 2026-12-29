// SpeedForce - a disabled control's value, and the road route on foot (user, 2026-12-21).
//
// What the game does (build 1.0.2.1, read from the image, tools\re):
//   GPS: game+0x7BC7E88 points to the GPS manager, +0x30 in it to four route slots of 0x2FB90 bytes: 0 is the map's
//   waypoint, 1 the mission's destination (GET_GPS_BLIP_ROUTE_FOUND reads only that one). In a slot: +0x10 the number of
//   points, +0x2F990 the kind of destination (0 none), +0x2F9BC flags, +0x2FA48 calculated, +0x2FA49 shown, +0x2FA78 the
//   length. Calculating (game+0x2A7AD20) and showing (game+0x936F50) both ask game+0x2A5CFF0, which says no for someone on
//   foot while flag 2 is set; every route starts with all flags set (game+0x2A7D060). So clearing that one flag gives the
//   runner the driver's route, calculated, drawn and kept up to date by the game itself. No code is changed.
//   Controls: GET_CONTROL_NORMAL finds the control's entry by its hash and asks game+0x4DB8640 for the value; option 8
//   of that function reads it although it is disabled (what GTA V's GET_DISABLED_CONTROL_NORMAL did).
#include "gamemem.h"
#include <windows.h>
#include <cstring>

namespace sf::gamemem {
namespace {
using A = uintptr_t;
constexpr uint32_t kBuild = 1794606036u;  // Xbox Series 1.0.2.1
constexpr A kGpsMgr = 0x7BC7E88, kSlotSize = 0x2FB90;
constexpr A kCtlOf = 0xA335D0, kFind = 0xB1B050, kElem = 0x501BDD0, kValue = 0x4DB8640, kCtlOptions = 0xA9B3F50;
constexpr uint32_t kNotOnFoot = 2;
constexpr A kMinimap = 0x74FC260;

struct Sig { A rva; uint8_t n; uint8_t b[20]; };
const Sig kGpsSig[] = {
    {0x936F20, 20, {0x48, 0x89, 0xD0, 0x49, 0x0F, 0xBE, 0xD0, 0x89, 0xD2, 0x48, 0x69, 0xD2, 0x90, 0xFB, 0x02, 0x00, 0x48, 0x01, 0xCA, 0x48}},  // the slot's size
    {0x9370D0, 8, {0x48, 0x8B, 0x05, 0xB1, 0x0D, 0x29, 0x07, 0xC3}},                                                                          // the manager
    {0x2A5D024, 14, {0x75, 0x0C, 0xF6, 0x86, 0xBC, 0xF9, 0x02, 0x00, 0x02, 0x0F, 0x94, 0xC0, 0xEB, 0x02}},                                    // on foot: flag 2
};
const Sig kCtlSig[] = {
    {kCtlOf, 16, {0x85, 0xC9, 0x75, 0x07, 0x31, 0xC9, 0xE9, 0x15, 0x00, 0x00, 0x00, 0x83, 0xF9, 0x01, 0x75, 0x07}},
    {kFind, 19, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xD6, 0x45, 0x85, 0xC0, 0x0F, 0x84, 0xCE, 0x00}},
    {kElem, 16, {0x66, 0x45, 0x85, 0xC0, 0x48, 0x89, 0xC8, 0x0F, 0x95, 0xC1, 0x45, 0x84, 0xC9, 0x74, 0x1D, 0x41}},
    {kValue, 20, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCF, 0x44, 0x89, 0xC6, 0x41, 0x89, 0xD0, 0x8B, 0x49, 0x04, 0x48, 0x8B}},
    {0x4DB86A0, 16, {0x0F, 0xB6, 0x51, 0x46, 0x44, 0x89, 0xC0, 0xC5, 0xF8, 0x57, 0xC0, 0x83, 0xE0, 0x08, 0xC1, 0xE8}},  // option 8
};

const Sig kMapSig[] = {
    {0x178A960, 8, {0x48, 0x8B, 0x05, 0xF9, 0x18, 0xD7, 0x05, 0xC3}},  // the minimap object
    {0x8B7EF9, 16, {0xC5, 0x7A, 0x10, 0x8F, 0xA4, 0x04, 0x00, 0x00, 0xC5, 0x7A, 0x10, 0x97, 0xA0, 0x04, 0x00, 0x00}},  // the zoom: times +0x4A4, times +0x4A0
    {0x8B7FF2, 5, {0xC5, 0xFA, 0x10, 0x7A, 0x30}},  // the zoom's settings
};

// The world's room: game+0x1D4B870 makes a pool (its name is only a hash there) of 48-byte places, game+0x3E42C80 takes
// them one by one for a tree and runs into an int 3 (game+0x3E42D40) when the free list is empty. In the pool: +0 the
// places, +8 the size of one, +0xC how many there are, +0x10 how many are taken.
constexpr A kRoom = 0x98CC210;
const Sig kRoomSig[] = {
    {0x1D4B87D, 6, {0x41, 0xB8, 0xFA, 0x2D, 0xE9, 0x77}},                          // the pool's name
    {0x1D4B8C1, 7, {0x48, 0x89, 0x3D, 0x48, 0x09, 0xB8, 0x07}},                    // where it is kept
    {0x3E42CB7, 10, {0x48, 0x8B, 0x41, 0x20, 0x48, 0x89, 0xC2, 0x83, 0xFA, 0xFE}},  // the empty free list
    {0x3E42CE6, 4, {0xF0, 0xFF, 0x41, 0x10}},                                      // the count
};

// The cameras of the scripts. ATTACH_CAM_TO_ENTITY marks the picture as a cut (+0xC4, bits 4 and 8) whenever the offset (+0x2F0) has
// moved by more than 5 cm, and hanging a camera up anew starts from no offset at all: every call is a cut. +0x258: whom it hangs on.
// The pool: +0 the cameras, +8 the size of one, +0xC how many, +0x28 a word for each place, +0x30 the bits that make a place a valid one.
constexpr A kCams = 0x9A631F0;
const Sig kCamSig[] = {
    {0x322B840, 8, {0x48, 0x83, 0xB9, 0x58, 0x02, 0x00, 0x00, 0x00}},  // whom it hangs on
    {0x322B84A, 8, {0xC5, 0xF8, 0x28, 0x89, 0xF0, 0x02, 0x00, 0x00}},  // the offset it had
    {0x322B8B4, 9, {0xC5, 0xF8, 0x29, 0x81, 0xF0, 0x02, 0x00, 0x00, 0xC3}},  // and gets
    {0x1B3A9E4, 7, {0x48, 0x8B, 0x15, 0x05, 0x88, 0xF2, 0x07}},        // number to camera
    {0x1B3AA03, 4, {0x47, 0x8B, 0x04, 0x88}},                          // the word of its place
};

A g_base = 0;
int g_cams = 0;
int g_room = 0;
A g_roomAt = 0;
int g_gps = 0, g_ctl = 0, g_map = 0;  // 0 not tried, 1 usable, -1 off for the session
bool g_cleared[2] = {};
float g_zoomOwn = 0, g_zoomSet = 0;  // the game's own factor before the first change, and what was written last

bool readable(A p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (A q = p & ~A(0xFFF); q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}
template <size_t N>
bool usable(int& state, const Sig (&sig)[N], const char* what) {
    if (state) return state > 0;
    state = -1;
    g_base = reinterpret_cast<A>(getGameBase());
    if (!g_base || getGameVersion() != kBuild) {
        log("%s: not build 1.0.2.1 (%u), off", what, getGameVersion());
        return false;
    }
    for (const Sig& s : sig)
        if (!readable(g_base + s.rva, s.n) || std::memcmp(reinterpret_cast<const void*>(g_base + s.rva), s.b, s.n) != 0) {
            log("%s: the game's code at %llx is not as expected, off", what, static_cast<unsigned long long>(s.rva));
            return false;
        }
    state = 1;
    log("%s: usable", what);
    return true;
}

template <class T>
T at(A p) { return *reinterpret_cast<volatile T*>(p); }

A slotAt(int slot) {  // inside __try only
    const A mgr = at<A>(g_base + kGpsMgr);
    if (!mgr) return 0;
    const A slots = at<A>(mgr + 0x30);
    return slots ? slots + slot * kSlotSize : 0;
}
bool readRoute(int slot, Route* r) {
    __try {
        const A s = slotAt(slot);
        if (!s) return false;
        r->type = at<uint8_t>(s + 0x2F990);
        r->flags = at<uint32_t>(s + 0x2F9BC);
        r->points = at<int>(s + 0x10);
        r->length = at<float>(s + 0x2FA78);
        r->ready = at<uint8_t>(s + 0x2FA48) == 1;
        r->visible = (at<uint8_t>(s + 0x2FA49) & 1) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool readPoint(int slot, int i, float* xyz) {
    __try {
        const A s = slotAt(slot);
        if (!s || i < 0 || i >= at<int>(s + 0x10) || i >= 0x9FF) return false;
        for (int k = 0; k < 3; k++) xyz[k] = at<float>(s + 0xA0 + i * 16 + k * 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// 1: the flag was changed, 0: nothing to do, -1: a fault
int setFoot(int slot, bool allow) {
    __try {
        const A s = slotAt(slot);
        if (!s || at<uint8_t>(s + 0x2F990) == 0) return 0;
        const uint32_t f = at<uint32_t>(s + 0x2F9BC), want = allow ? f & ~kNotOnFoot : f | kNotOnFoot;
        if (f == want) return 0;
        *reinterpret_cast<volatile uint32_t*>(s + 0x2F9BC) = want;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
// 1: read, 0: the control has no entry now, -1: a fault
int readControl(uint32_t hash, float* out) {
    __try {
        const A ctl = reinterpret_cast<A(__fastcall*)(int)>(g_base + kCtlOf)(0);
        if (!ctl) return 0;
        alignas(8) uint8_t id[8] = {};
        reinterpret_cast<void*(__fastcall*)(A, void*, uint32_t)>(g_base + kFind)(ctl + 0x2C0, id, hash);
        const uint16_t index = static_cast<uint16_t>(id[0] | id[1] << 8);
        const A list = at<A>(ctl + 0x308);
        if (!index || !list) return 0;
        const A e = reinterpret_cast<A(__fastcall*)(A, uint8_t, uint16_t, uint8_t)>(g_base + kElem)(list, at<uint8_t>(ctl + 0x2A45), index, id[2]);
        if (!e || !(at<uint8_t>(e + 0x158) & 2)) return 0;
        const uint32_t options = at<uint32_t>(g_base + kCtlOptions) | 8u;
        *out = reinterpret_cast<float(__fastcall*)(A, int, uint32_t)>(g_base + kValue)(e + 0xD0, 0, options);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
A minimap() {  // inside __try only; 0 while it has no settings
    const A m = at<A>(g_base + kMinimap);
    return m && at<A>(m + 0x498) ? m : 0;
}
// 1: written, 0: nothing to do, -1: a fault
int setZoom(float factor) {
    __try {
        const A m = minimap();
        if (!m) return 0;
        const float now = at<float>(m + 0x4A0);
        if (g_zoomSet == 0 || now != g_zoomSet) {  // the first time, or the game has written its own since
            if (!(now > 0.001f && now < 1000.f)) return 0;
            g_zoomOwn = now;
        }
        const float want = g_zoomOwn * factor;
        if (now != want) *reinterpret_cast<volatile float*>(m + 0x4A0) = want;
        g_zoomSet = factor == 1.f ? 0 : want;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool readMap(float* v, int n, float* cfgv, int m2, uint8_t* flags) {
    static const int off[] = {0x4A0, 0x4A4, 0x98, 0xA0, 0xA4, 0xA8, 0x218, 0x21C, 0x220, 0x408, 0x428};
    static const int foff[] = {0x411, 0x489, 0x501, 0x4C8};
    __try {
        const A m = minimap();
        if (!m) return false;
        for (int i = 0; i < n; i++) v[i] = at<float>(m + off[i]);
        const A c = at<A>(m + 0x498);
        for (int i = 0; i < m2; i++) cfgv[i] = at<float>(c + i * 4);
        for (int i = 0; i < 4; i++) flags[i] = at<uint8_t>(m + foff[i]);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

void minimapZoom(float factor) {
    if (factor == 1.f && g_zoomSet == 0) return;
    if (!usable(g_map, kMapSig, "minimap")) return;
    if (setZoom(factor) < 0) {
        g_map = -1;
        log("minimap: a fault while setting the zoom, off for this session");
    }
}
void restore() {
    routeOnFoot(false);
    minimapZoom(1.f);
}
bool worldRoom(int& used, int& all) {
    if (!usable(g_room, kRoomSig, "world room")) return false;
    if (!g_roomAt) {
        if (!readable(g_base + kRoom, 8)) return false;
        const A p = at<A>(g_base + kRoom);
        if (!readable(p, 0x38)) return false;
        if (at<int>(p + 8) != 48 || at<int>(p + 0xC) < 1000 || at<int>(p + 0xC) > 0x40000) {
            log("world room: the pool is not as expected (%d places of %d bytes), off", at<int>(p + 0xC), at<int>(p + 8));
            g_room = -1;
            return false;
        }
        g_roomAt = p;  // (made once at the game's start, and there until it ends)
        log("world room: %d of %d places taken", at<int>(p + 0x10), at<int>(p + 0xC));
    }
    used = at<int>(g_roomAt + 0x10), all = at<int>(g_roomAt + 0xC);
    return used >= 0 && used <= all;
}

namespace {
A camAt(int cam) {
    const A pool = at<A>(g_base + kCams);
    const uint32_t n = static_cast<uint32_t>(cam), i = n >> 8;
    if (!pool || i >= at<uint32_t>(pool + 0xC)) return 0;
    const uint32_t word = at<uint32_t>(at<A>(pool + 0x28) + i * 4ull);
    if ((word >> 24) != (n & 0x7F) || (~word & at<uint32_t>(pool + 0x30)) || ((word ^ (n << 24)) & 0x7F000000)) return 0;
    return at<A>(pool) + static_cast<uint64_t>(i) * at<uint32_t>(pool + 8);
}
bool writeCamOffset(int cam, const Vector3& o) {
    __try {
        const A c = camAt(cam);
        if (!c || (c & 15) || !at<A>(c + 0x258)) return false;
        float* v = reinterpret_cast<float*>(c + 0x2F0);
        if (!(std::fabs(v[0]) < 60.f && std::fabs(v[1]) < 60.f && std::fabs(v[2]) < 60.f)) return false;  // (not an offset)
        v[0] = o.x, v[1] = o.y, v[2] = o.z;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}
bool camOffsetUsable() { return usable(g_cams, kCamSig, "camera offset"); }
bool camOffset(int cam, const Vector3& o) { return cam >= 0 && camOffsetUsable() && writeCamOffset(cam, o); }

float minimapCarFactor() {
    float v[1], c[16];
    uint8_t f[4];
    if (!usable(g_map, kMapSig, "minimap") || !readMap(v, 1, c, 16, f)) return 0;
    return c[3] > 0.01f && c[3] < 10.f ? c[3] : 0;
}
void logMinimap() {
    float v[11], c[16];
    uint8_t f[4];
    if (!usable(g_map, kMapSig, "minimap") || !readMap(v, 11, c, 16, f)) return log("minimap: cannot be read");
    log("minimap: +4a0 %.3f, +4a4 %.3f, +98 %.2f, +a0 %.3f %.3f %.3f, tilt %.2f, ease %.3f %.3f, +408 %.2f, z %.1f; flags 411 %d, 489 %d, 501 %d, 4c8 %d", v[0], v[1], v[2], v[3],
        v[4], v[5], v[6], v[7], v[8], v[9], v[10], f[0], f[1], f[2], f[3]);
    log("minimap settings: %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f", c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10],
        c[11], c[12], c[13], c[14], c[15]);
}

bool control(uint32_t hash, float& out) {
    if (!usable(g_ctl, kCtlSig, "controls")) return false;
    float v = 0;
    const int r = readControl(hash, &v);
    if (r < 0) {
        g_ctl = -1;
        log("controls: a fault while reading %08x, off for this session", hash);
    }
    if (r <= 0 || !std::isfinite(v)) return false;
    out = clampf(v, -1.f, 1.f);
    return true;
}

Route route(int slot) {
    Route r;
    if (slot < 0 || slot > 1 || !usable(g_gps, kGpsSig, "gps")) return r;
    r.ok = readRoute(slot, &r);
    if (!std::isfinite(r.length) || r.length < 0.f || r.length > 200000.f) r.length = 0;
    return r;
}

bool routePoint(int slot, int i, Vector3& out) {
    float v[3];
    if (slot < 0 || slot > 1 || !usable(g_gps, kGpsSig, "gps") || !readPoint(slot, i, v)) return false;
    if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) return false;
    out.x = v[0], out.y = v[1], out.z = v[2];
    return true;
}

void routeOnFoot(bool on) {
    if (!on && !g_cleared[0] && !g_cleared[1]) return;
    if (!usable(g_gps, kGpsSig, "gps")) return;
    for (int s = 0; s < 2; s++) {
        if (!on && !g_cleared[s]) continue;
        const int r = setFoot(s, on);
        if (r < 0) {
            g_gps = -1;
            log("gps: a fault while changing the route's flags, off for this session");
            return;
        }
        if (r > 0) log("gps: %s: the road route %s", s ? "mission" : "waypoint", on ? "is on for the runner" : "is the game's own again");
        g_cleared[s] = on;
    }
}
}  // namespace sf::gamemem
