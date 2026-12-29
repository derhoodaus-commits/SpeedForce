// SpeedForce - small hooks into the game's code; see hook.h.
#include "hook.h"

#include <tlhelp32.h>

#include <cstring>

namespace sf::hook {
namespace {
using A = uintptr_t;
constexpr int kBuild = 1794606036;
A g_base = 0;
uint8_t* g_page = nullptr;
size_t g_used = 0;
constexpr size_t kPage = 0x200000;  // 2 MB

uint8_t* nearPage() {
    if (g_page) return g_page;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const A gran = si.dwAllocationGranularity;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(g_base + dos->e_lfanew);
    const A end = g_base + nt->OptionalHeader.SizeOfImage;
    // within reach of a 32-bit jump from anywhere in the image: 1.5 GB is safe on both sides
    for (int side = 0; side < 2 && !g_page; side++) {
        A at = side == 0 ? (g_base - kPage) / gran * gran : (end + gran) / gran * gran;
        for (int i = 0; i < 24000 && !g_page; i++) {
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery(reinterpret_cast<void*>(at), &mi, sizeof mi)) break;
            if (mi.State == MEM_FREE && reinterpret_cast<A>(mi.BaseAddress) + mi.RegionSize >= at + kPage)
                g_page = static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(at), kPage, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
            if (side == 0) {
                const A next = mi.State == MEM_FREE ? at - gran : reinterpret_cast<A>(mi.AllocationBase) - kPage;
                at = next / gran * gran;
                if (at + 0x60000000 < g_base || at < 0x10000) break;
            } else {
                at = (reinterpret_cast<A>(mi.BaseAddress) + mi.RegionSize + gran - 1) / gran * gran;
                if (at > g_base + 0x60000000) break;
            }
        }
    }
    return g_page;
}
bool sameBytes(A at, const void* b, size_t n) {
    __try {
        return std::memcmp(reinterpret_cast<const void*>(at), b, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

bool ready() {
    if (!g_base) g_base = reinterpret_cast<A>(getGameBase());
    return g_base && getGameVersion() == kBuild && nearPage();
}
uint8_t* page(size_t bytes) {
    if (!nearPage() || g_used + bytes + 16 > kPage) return nullptr;
    uint8_t* p = g_page + g_used;
    g_used = (g_used + bytes + 15) & ~size_t(15);
    return p;
}
bool write(A at, const void* bytes, size_t n) {
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), n, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(reinterpret_cast<void*>(at), bytes, n);
    VirtualProtect(reinterpret_cast<void*>(at), n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), n);
    return true;
}
static bool hold(void (*work)(void*), void* arg, const A* from, const A* to, int ranges, bool (*inside)(A)) {
    // everything that needs memory happens before the first thread is held
    static DWORD ids[2048];
    static HANDLE hs[2048];
    static CONTEXT ctx;
    const DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
    for (int attempt = 0; attempt < 40; attempt++) {
        int n = 0;
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return false;
        THREADENTRY32 te{sizeof te};
        if (Thread32First(snap, &te)) do {
                if (te.th32OwnerProcessID == pid && te.th32ThreadID != me && n < 2048) ids[n++] = te.th32ThreadID;
            } while (Thread32Next(snap, &te));
        CloseHandle(snap);
        int m = 0;
        for (int i = 0; i < n; i++)
            if (const HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, ids[i])) hs[m++] = h;
        bool clear = true;
        int held = 0;
        for (; held < m; held++) {
            if (SuspendThread(hs[held]) == DWORD(-1)) continue;
            ctx.ContextFlags = CONTEXT_CONTROL;
            if (!GetThreadContext(hs[held], &ctx)) continue;
            for (int r = 0; r < ranges; r++)
                if (ctx.Rip > from[r] && ctx.Rip < to[r]) clear = false;  // on the first byte is fine: it runs the jump then
            if (inside && inside(ctx.Rip)) clear = false;
            if (!clear) { held++; break; }
        }
        if (clear) work(arg);
        for (int i = 0; i < held; i++) ResumeThread(hs[i]);
        for (int i = 0; i < m; i++) CloseHandle(hs[i]);
        if (clear) return true;
        Sleep(1);
    }
    return false;
}
bool frozen(void (*work)(void*), void* arg, const A* from, const A* to, int ranges) { return hold(work, arg, from, to, ranges, nullptr); }
bool frozenIf(void (*work)(void*), void* arg, bool (*inside)(A)) { return hold(work, arg, nullptr, nullptr, 0, inside); }

namespace {
struct Job { Def* d; int n; uint8_t jump[64][16]; bool ok; bool back; };
void apply(void* v) {
    Job& j = *static_cast<Job*>(v);
    j.ok = true;
    for (int i = 0; i < j.n; i++) {
        const Def& d = j.d[i];
        if (!write(g_base + d.rva, j.back ? static_cast<const void*>(d.bytes) : j.jump[i], d.len)) j.ok = false;
    }
}
}  // namespace
bool install(Def* d, int n) {
    if (!ready() || n > 64) return false;
    for (int i = 0; i < n; i++)
        if (!d[i].on && !sameBytes(g_base + d[i].rva, d[i].bytes, d[i].len)) {
            log("hook: game+%x does not hold what it must: nothing changed", d[i].rva);
            return false;
        }
    static Job j;
    j.d = d, j.n = n, j.back = false;
    A from[64], to[64];
    for (int i = 0; i < n; i++) {
        // the way to our function: 14 bytes near the code (jmp [rip]), then the trampoline
        uint8_t* s = page(14 + d[i].len + 14);
        if (!s) return false;
        const auto far14 = [](uint8_t* p, A to) {
            p[0] = 0xFF, p[1] = 0x25, std::memset(p + 2, 0, 4);
            std::memcpy(p + 6, &to, 8);
        };
        if (d[i].call) {
            // the place of a call: what stands before it runs first, then our function in place of the called one. Our call
            // sits at the very end, so whoever is inside comes back to where the game's own call would have
            const int pre = d[i].len - d[i].call;
            uint8_t* own = page(16);
            if (!own || pre + 14 > 14 + d[i].len + 14 || d[i].len < 5 || d[i].bytes[pre] != '\xFF') return false;
            std::memcpy(s, d[i].bytes, pre);
            far14(s + pre, reinterpret_cast<A>(d[i].detour));
            std::memcpy(own, d[i].bytes + pre, d[i].call);
            own[1] = static_cast<uint8_t>(own[1] + 0x10);  // call [..] -> jmp [..]
            if (d[i].original) *d[i].original = own;
            const int32_t rel = static_cast<int32_t>(reinterpret_cast<A>(s) - (g_base + d[i].rva + d[i].len));
            std::memset(j.jump[i], 0x90, 16);
            j.jump[i][d[i].len - 5] = 0xE8;
            std::memcpy(j.jump[i] + d[i].len - 4, &rel, 4);
            from[i] = g_base + d[i].rva, to[i] = from[i] + d[i].len;
            continue;
        }
        far14(s, reinterpret_cast<A>(d[i].detour));
        if (d[i].tail) std::memcpy(s + 14, d[i].bytes, d[i].tail);  // nothing comes after it
        else std::memcpy(s + 14, d[i].bytes, d[i].len);
        if (!d[i].tail) far14(s + 14 + d[i].len, g_base + d[i].rva + d[i].len);
        if (d[i].original) *d[i].original = s + 14;
        const int32_t rel = static_cast<int32_t>(reinterpret_cast<A>(s) - (g_base + d[i].rva + 5));
        std::memset(j.jump[i], 0xCC, 16);
        j.jump[i][0] = 0xE9;
        std::memcpy(j.jump[i] + 1, &rel, 4);
        from[i] = g_base + d[i].rva, to[i] = from[i] + d[i].len;
    }
    if (!frozen(apply, &j, from, to, n) || !j.ok) return false;
    for (int i = 0; i < n; i++) d[i].on = true;
    return true;
}
void remove(Def* d, int n) {
    static Job j;
    A from[64], to[64];
    int k = 0;
    static Def back[64];
    for (int i = 0; i < n && k < 64; i++)
        if (d[i].on) back[k] = d[i], from[k] = g_base + d[i].rva, to[k] = from[k] + d[i].len, k++;
    if (!k) return;
    j.d = back, j.n = k, j.back = true;
    if (!frozen(apply, &j, from, to, k)) log("hook: could not hold the threads to put %d places back", k);
    for (int i = 0; i < n; i++) d[i].on = false;
}
}  // namespace sf::hook
