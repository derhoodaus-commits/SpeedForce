// SpeedForce - small hooks into the game's code (build 1.0.2.1 only): the start of a function jumps to one of ours, the
// bytes that stood there run in a "trampoline". All other threads are held while the bytes change, and none may stand in
// them; every place is compared with the bytes it must hold first. Everything is put back when the plugin goes.
#pragma once
#include "common.h"

namespace sf::hook {
struct Def {
    uint32_t rva;
    uint8_t len;          // whole instructions, at least 5 bytes, nothing in them relative to the place (tools/re/ghook.py)
    const char* bytes;    // what must stand there
    void* detour;
    void** original;      // the trampoline (may be null when the detour replaces the function altogether)
    uint8_t call = 0;     // not 0: no function's start but the place of a call in the game: the bytes end in "call [reg + n]" of
                          // this many bytes, the detour stands in for the called function (original: what is called)
    uint8_t tail = 0;     // not 0: a function's last jump, "jmp [reg + n]" of this many bytes, with padding behind it: the detour
                          // stands in for what it leads to (original: that jump)
    bool on = false;
};
bool ready();                       // the game's build is the known one and there is a page near its code
bool install(Def* d, int n);        // all or none
void remove(Def* d, int n);
uint8_t* page(size_t bytes);        // room near the game's code (never freed: a thread could still be in it)
bool frozen(void (*work)(void*), void* arg, const uintptr_t* from, const uintptr_t* to, int ranges);  // with every other thread held outside these ranges
bool frozenIf(void (*work)(void*), void* arg, bool (*inside)(uintptr_t rip));  // the same, INSIDE says where nobody may stand
bool write(uintptr_t at, const void* bytes, size_t n);  // into the game's code (only inside frozen())
}  // namespace sf::hook
