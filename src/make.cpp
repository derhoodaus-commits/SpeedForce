// SpeedForce - people, cars, things and weapons made without a stutter (1.2.2).
//
// The cause of "everything stutters" while he had stars (user, 2026-12-28): with every police car the mod sent, five frames took
// 60 to 100 ms, in his log each time. The game makes things in tasks, and a task needs the number its type has in the running
// script program. ViceHook looks that up in the list of all types and remembers only the last one asked for: car, man, weapon,
// man, weapon are five searches of the whole list, on the game's thread. Here the list is gone through once for all four types,
// a millisecond in every frame, and the numbers are kept for each program.
//
// The calls themselves, the look-up and the way a task is held are those of ViceHook 0.10.1 (src/spawn.cpp):
// MIT License
//
// Copyright (c) 2026 Ethan Aldrich
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
#include "make.h"

#include <intrin.h>

#include <cstring>

namespace sf::make {
namespace {
using A = uint64_t;
constexpr uint32_t kBuild = 1794606036u;
enum { OBJECT, VEHICLE_, PED_, GIVE, TYPES };
const A kTask[TYPES] = {0x5A67CA801EB43EC7ull, 0xB160382E3F59FF92ull, 0x50C400F33D4A0D55ull, 0x8DD851918FCDCCA4ull};
constexpr A kPin = 0x381A110, kUnpin = 0x205D410;

A g_base = 0;
int g_state = 0;  // 0 not tried, 1 usable, -1 ViceHook makes them
int g_slot = -1;

struct Program {
    A at = 0;
    uint32_t token[TYPES] = {};
    A record[TYPES] = {};  // where the type is written down: checked before every use
    uint32_t range = 0, next = 0;
    bool done = false;
};
Program g_programs[8];
int g_used = 0;

bool copy(A p, void* out, size_t n) {
    if (p < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(p), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool usable() {
    if (g_state) return g_state > 0;
    g_state = -1;
    static const uint8_t pin[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x89, 0xD7, 0x8B, 0x05};
    static const uint8_t unpin[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x39, 0x00, 0x48, 0x89, 0xCE};
    uint8_t b[20];
    g_base = reinterpret_cast<A>(getGameBase());
    if (!g_base || getGameVersion() != kBuild || !copy(g_base + kPin, b, sizeof(pin)) || std::memcmp(b, pin, sizeof(pin)) || !copy(g_base + kUnpin, b, sizeof(unpin)) || std::memcmp(b, unpin, sizeof(unpin))) {
        log("make: not the version of the game this was written for, ViceHook makes people and cars");
        return false;
    }
    log("make: usable");
    return g_state = 1, true;
}
bool inGame(A p) {
    static A end = 0;
    if (!end) {
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(g_base + reinterpret_cast<const IMAGE_DOS_HEADER*>(g_base)->e_lfanew);
        end = g_base + nt->OptionalHeader.SizeOfImage;
    }
    return p >= g_base && p < end;
}
A blockAt(int slot) {
    A b = 0;
    return copy(__readgsqword(0x58) + static_cast<A>(slot) * 8, &b, 8) ? b : 0;
}
A callProgram(A f, A ctx) {
    __try {
        return reinterpret_cast<A (*)(A)>(f)(ctx);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
A programVia(int slot) {
    const A blk = blockAt(slot);
    A ctx = 0, vt = 0, f = 0, tab = 0;
    uint32_t count = 0;
    if (!blk || !copy(blk + 0x1478, &ctx, 8) || !ctx || !copy(ctx, &vt, 8) || !inGame(vt) || !copy(vt + 0x20, &f, 8) || !inGame(f)) return 0;
    const A prog = callProgram(f, ctx);
    if (!prog || !copy(prog + 0x144, &count, 4) || !count || !copy(prog + 0x148, &tab, 8) || !tab) return 0;
    return prog;
}
A program() {
    if (g_slot >= 0)
        if (const A p = programVia(g_slot)) return p;
    for (int k = 0; k < 128; k++)
        if (const A p = programVia(k)) return g_slot = k, p;
    return 0;
}
// goes on through the types from RECS on; the place of the first of ours, or END
uint32_t look(A recs, uint32_t from, uint32_t end, int& which) {
    __try {
        for (uint32_t i = from; i < end; i++) {
            const A h = *reinterpret_cast<const A*>(recs + i * 136ull + 0x10);
            for (int k = 0; k < TYPES; k++)
                if (h == kTask[k]) return which = k, i;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return which = -1, end;
}
double msNow() {
    static double per = 0;
    LARGE_INTEGER q;
    if (per == 0) QueryPerformanceFrequency(&q), per = 1000.0 / static_cast<double>(q.QuadPart);
    QueryPerformanceCounter(&q);
    return static_cast<double>(q.QuadPart) * per;
}
// goes on with the search for at most MS; true when it is done
bool search(Program& p, double ms) {
    const double t0 = msNow();
    uint32_t count = 0;
    A tab = 0;
    if (p.done) return true;
    if (!copy(p.at + 0x144, &count, 4) || !copy(p.at + 0x148, &tab, 8)) return p.done = true;
    while (p.range < count && p.range < 64) {
        struct { A mod, x; uint32_t base, end; } e;
        A recs = 0;
        if (!copy(tab + p.range * 24ull, &e, 24) || !copy(e.mod + 0x30, &recs, 8) || e.end <= e.base) { p.range++, p.next = 0; continue; }
        const uint32_t n = e.end - e.base;
        while (p.next < n) {
            const uint32_t to = std::min(n, p.next + 1024);
            int k = -1;
            const uint32_t at = look(recs, p.next, to, k);
            if (k >= 0) {
                if (!p.token[k]) p.token[k] = e.base + at, p.record[k] = recs + at * 136ull + 0x10;
                p.next = at + 1;
                if (p.token[OBJECT] && p.token[VEHICLE_] && p.token[PED_] && p.token[GIVE]) return p.done = true;
            } else p.next = to;
            if (msNow() - t0 > ms) return false;
        }
        p.range++, p.next = 0;
    }
    return p.done = true;
}
Program* known(A at) {
    for (Program& p : g_programs)
        if (p.at == at) return &p;
    Program& p = g_programs[g_used++ & 7];
    p = Program{}, p.at = at;
    return &p;
}
uint32_t token(int type) {
    const A at = program();
    if (!at) return 0;
    Program* p = known(at);
    for (int go = 0; go < 2; go++) {
        if (!p->done) {
            const double t = msNow();
            search(*p, 1e9);
            if (cfg.test) log("make: the numbers looked up in one go, %.0f ms", msNow() - t);
        }
        A h = 0;
        if (p->token[type] && copy(p->record[type], &h, 8) && h == kTask[type]) return p->token[type];
        *p = Program{}, p->at = at;  // (another program at the same place)
    }
    return 0;
}
bool hold(A f, void* a, void* b) {
    __try {
        reinterpret_cast<void (*)(void*, void*)>(f)(a, b);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
A held(uint32_t handle) {  // where the task is now (the game moves them about)
    A blk = g_slot >= 0 ? blockAt(g_slot) : 0, ctx = 0, slots = 0, v = 0;
    uint32_t stride = 0;
    if (!blk || !copy(blk + 0x1470, &ctx, 8) || !copy(ctx + 0x1610, &slots, 8) || !copy(ctx + 0x161C, &stride, 4)) return 0;
    return copy(slots + ((handle >> 4) & 0xFFFFFF) * static_cast<A>(stride), &v, 8) ? v & 0x00FFFFFFFFFFFFFFull : 0;
}
// holds the task a call returned, waits for it and takes what it made out of it
bool finish(A task, Entity* out) {
    if (out) *out = Entity{};
    A holder[4] = {}, q[8] = {};
    if (!copy(task, q, sizeof(q)) || !hold(g_base + kPin, holder, reinterpret_cast<void*>(task)) || !static_cast<uint32_t>(holder[0])) return false;
    for (int frame = 0; frame < 300; frame++) {
        const A at = held(static_cast<uint32_t>(holder[0]));
        if (at && copy(at, q, sizeof(q)) && ((q[2] >> 16) & 0xFF) == 5) {
            hold(g_base + kUnpin, holder, nullptr);  // (only now: earlier would damage the game's memory)
            if (q[4]) return false;
            if (out) std::memcpy(out, &q[5], sizeof(Entity));
            return !out || out->valid();
        }
        scriptWait(0);
    }
    return false;
}
A call(uint64_t native, const A* cells, int n) {
    nativeInit(native);
    for (int i = 0; i < n; i++) nativePush64(cells[i]);
    return nativeCall()[0];
}
}  // namespace

void warm() {
    if (!usable()) return;
    const A at = program();
    if (!at) return;
    Program* p = known(at);
    if (p->done) return;
    int frames = 1;
    const double t = now();
    while (p->at == at && !search(*p, 1.0)) scriptWait(0), frames++;
    if (cfg.test) log("make: the numbers looked up in %d frames, %.1f s (%x %x %x %x)", frames, now() - t, p->token[0], p->token[1], p->token[2], p->token[3]);
}
bool object(uint64_t key, const Vector3& pos, Object* out) {
    const uint32_t tk = usable() ? token(OBJECT) : 0;
    if (!tk) return spawnObject(key, pos, out) != FALSE;
    A c[11] = {key, 0, 0, 0, 1, 0, 0, 0, 0, 0, tk};
    std::memcpy(&c[1], &pos, 16);
    return finish(call(0xB5D931480F975EE7ull, c, 11), out);
}
bool ped(uint64_t key, const Vector3& pos, float heading, Ped* out) {
    const uint32_t tk = usable() ? token(PED_) : 0;
    if (!tk) return spawnPed(key, pos, heading, out) != FALSE;
    A c[14] = {key, 0, 0, 0, 1, 0, 1, 0, 0, static_cast<uint32_t>(-15793149), 1, 0, 0, tk};
    std::memcpy(&c[1], &pos, 16);
    std::memcpy(&c[3], &heading, 4);
    if (!finish(call(0x84FAC91ED5FE7B56ull, c, 14), out)) return false;
    const A v[3] = {out->a, out->b, 1};
    call(0x37B27ED0E86B4B03ull, v, 3);  // (made hidden)
    return true;
}
bool vehicle(uint64_t key, const Vector3& pos, float heading, Vehicle* out) {
    const uint32_t tk = usable() ? token(VEHICLE_) : 0;
    if (!tk) return spawnVehicle(key, pos, heading, out) != FALSE;
    A c[14] = {key, 0, 0, 0xFFFFFFFF00000000ull};
    std::memcpy(&c[4], &pos, 12);
    std::memcpy(&c[6], &heading, 4);
    c[7] = 0x10100, c[10] = 0xBF80000000000000ull, c[13] = tk;
    return finish(call(0xE964952958DEF7B3ull, c, 14), out);
}
bool weapon(const Ped& p, uint32_t key) {
    const uint32_t tk = usable() && key ? token(GIVE) : 0;
    if (!tk) return giveWeapon(p, key) != FALSE;
    uint32_t r[12] = {};
    r[4] = key, r[6] = 2, r[7] = 0xFFFFFFFF, r[9] = 0xE4DF46D5;
    A c[10] = {};
    std::memcpy(&c[0], &p, sizeof(Entity));
    std::memcpy(&c[2], r, sizeof(r));
    c[9] = tk;
    return finish(call(0xF6B90B9A3B4F8493ull, c, 10), nullptr);
}
}  // namespace sf::make
