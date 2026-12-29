// SpeedForce - tests only: which objects of the game belong to a person (2026-12-23). Wide trousers and long skirts are cloth the game
// works out for itself; whoever wears some has an object the others lack. Reads only: from the person's object along every pointer, a few
// steps deep, and writes down the kind (its table of functions) and the way of each object met. "objects": one file a test person.
#include "hook.h"
#include "movement.h"

#include <cstdio>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace sf::clothlab {
namespace {
using A = uintptr_t;
A g_lo = 0, g_hi = 0;
bool peek(A a, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
struct Node { A at; int up, off, depth; };
}  // namespace

void write(const Ped& p, int index) {
    if (!g_lo) g_lo = reinterpret_cast<A>(getGameBase()), g_hi = g_lo + 0xB06D000;
    const A ped = p.valid() ? warp::pedPointer(p) : 0;
    if (!ped) return;
    std::vector<Node> all{{ped, -1, 0, 0}};
    std::vector<A> kind{0};
    std::unordered_set<A> seen{ped};
    peek(ped, &kind[0], 8);
    static A words[0x2000 / 8];
    int faults = 0;
    for (size_t i = 0; i < all.size() && all.size() < 6000 && faults < 3000; i++) {
        const Node n = all[i];
        if (n.depth >= 5) continue;
        size_t size = n.depth == 0 ? 0x2000 : kind[i] ? 0x800 : 0x80;
        while (size > 0x40 && !peek(n.at, words, size)) size /= 2, faults++;
        if (size <= 0x40) continue;
        for (size_t k = kind[i] ? 1 : 0; k < size / 8 && all.size() < 6000; k++) {
            const A v = words[k];
            if (v < 0x10000 || v > 0x7FFFFFFFFFFull || (v & 7) || (v >= g_lo && v < g_hi) || seen.count(v)) continue;
            A t = 0;
            if (!peek(v, &t, 8)) { faults++; continue; }
            const bool object = t >= g_lo && t < g_hi;
            if (!object && !kind[i]) continue;  // (at most one list of pointers between two objects)
            seen.insert(v);
            all.push_back({v, static_cast<int>(i), static_cast<int>(k * 8), n.depth + 1});
            kind.push_back(object ? t : 0);
        }
    }
    FILE* f = nullptr;
    if (_wfopen_s(&f, (dir() + L"SpeedForce\\vt_" + std::to_wstring(index) + L".txt").c_str(), L"w") || !f) return;
    int objects = 0;
    for (size_t i = 0; i < all.size(); i++) {
        if (!kind[i]) continue;
        char way[120] = "";
        for (int k = static_cast<int>(i); all[k].up >= 0; k = all[k].up) {
            char one[24], rest[120];
            strcpy_s(rest, way);
            sprintf_s(one, "%x", all[k].off);
            sprintf_s(way, "%s%s%s", one, rest[0] ? "." : "", rest);
        }
        fprintf(f, "%07llx %d %s %llx\n", static_cast<unsigned long long>(kind[i] - g_lo), all[i].depth, way, static_cast<unsigned long long>(all[i].at)), objects++;
    }
    fclose(f);
    log("objects: person %d: %d objects, %d places looked at, %d not readable", index, objects, static_cast<int>(all.size()), faults);
}
}  // namespace sf::clothlab
