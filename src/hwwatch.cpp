// SpeedForce - tests: who writes to a place in memory? The processor's own watch (debug register 0) in every thread of
// the game for a second or two; a line in SpeedForce\hw.txt for each piece of code that wrote there, how often, by how
// much it changed the number, on whose clock and by whom it was called. Command: hw vel|pos|ped+HEX|inst+HEX|col+HEX S [axis] [r]
#include <windows.h>

#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "common.h"
#include "movement.h"
#include "pclock.h"
#include "test.h"

namespace sf::tracer { int chainCtx(const CONTEXT* c, uintptr_t* out, int n); }
namespace sf::hwwatch {
namespace {
using A = uintptr_t;
struct Hit { std::atomic<A> key{0}, rip{0}; std::atomic<int> n{0}; std::atomic<int> his{0}; uint32_t sys = 0; float sum = 0, abs = 0, first = 0; A back[16] = {}; int backs = 0; A arg[4] = {}; int where = 0; uint8_t mem[2][0x90] = {}; };  // mem: what the first two arguments point to
constexpr int kHits = 96;
Hit g_hits[kHits];
std::atomic<A> g_at{0};
std::atomic<int> g_all{0};
std::atomic<bool> g_exec{false}, g_wide{false};  // the place is code: every call of it (x:g+HEX)
A g_ped = 0, g_ped28 = 0, g_more[4] = {};  // g_more: up to four functions at once
float g_last = 0;
void* g_veh = nullptr;
Worker g_thread;
std::atomic<bool> g_quit{false};

void peek(A from, uint8_t* to) {
    __try { memcpy(to, reinterpret_cast<const void*>(from), 0x90); } __except (EXCEPTION_EXECUTE_HANDLER) { memset(to, 0, 0x90); }
}
LONG CALLBACK onStep(EXCEPTION_POINTERS* x) {
    if (x->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = x->ContextRecord;
    if (!(c->Dr6 & (g_wide || g_exec ? 15 : 1))) return EXCEPTION_CONTINUE_SEARCH;
    const int which = c->Dr6 & 1 ? 0 : c->Dr6 & 2 ? 1 : c->Dr6 & 4 ? 2 : 3;
    c->Dr6 = 0;
    const A at = g_at.load();
    if (!at) {  // late: this thread still had it set
        c->Dr7 = 0, c->Dr0 = c->Dr1 = c->Dr2 = c->Dr3 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (g_exec) c->EFlags |= 0x10000;  // (go on past the place itself)
    g_all++;
    const float now = *reinterpret_cast<const float*>(at), d = now - g_last;
    g_last = now;
    A back[16] = {};
    const int backs = tracer::chainFrom(c->Rip, c->Rsp, back, 15);
    A key = c->Rip;  // each way to a place counts for itself
    for (int i = 0; i < backs && i < 7; i++) key = key * 1099511628211ull ^ back[i];
    for (Hit& h : g_hits) {
        A is = h.key.load();
        const bool fresh = !is && h.key.compare_exchange_strong(is, key);
        if (fresh) is = key, h.rip = c->Rip;
        if (is != key) continue;
        h.n++;
        h.sum += d, h.abs += d < 0 ? -d : d;
        if (g_exec) {
            for (const A v : {static_cast<A>(c->Rcx), static_cast<A>(c->Rdx), static_cast<A>(c->R8), static_cast<A>(c->R9)}) if (v && (v == g_ped || v == g_ped28)) { h.his++; break; }
        } else if (pclock::onHisClock()) h.his++;
        if (fresh) {
            h.first = d, h.sys = pclock::systemNow();
            for (int i = 0; i < 16; i++) h.back[i] = back[i];
            h.backs = backs;
            h.where = which, h.arg[0] = c->Rcx, h.arg[1] = c->Rdx, h.arg[2] = c->R8, h.arg[3] = c->R9;
            if (g_exec) peek(c->Rcx, h.mem[0]), peek(c->Rdx, h.mem[1]);
        }
        break;
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}
void arm(A at, bool reads) {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    const DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
    THREADENTRY32 te{sizeof te};
    static CONTEXT c;
    if (Thread32First(snap, &te)) do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
            const HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
            if (!h) continue;
            if (SuspendThread(h) != DWORD(-1)) {
                c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                if (GetThreadContext(h, &c)) {
                    c.Dr0 = at, c.Dr6 = 0;
                    if (at && g_exec) c.Dr1 = g_more[1], c.Dr2 = g_more[2], c.Dr3 = g_more[3];
                    else if (g_wide || !at) c.Dr1 = at ? at + 8 : 0, c.Dr2 = at ? at + 16 : 0, c.Dr3 = at ? at + 24 : 0;
                    c.Dr7 = at && g_wide ? 0x55ull | 0x9999ull << 16 : at ? (g_exec ? 1ull | (g_more[1] ? 4ull : 0) | (g_more[2] ? 16ull : 0) | (g_more[3] ? 64ull : 0) : 1ull | (reads ? 3ull : 1ull) << 16 | 3ull << 18) : 0;  // four bytes, local
                    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                    SetThreadContext(h, &c);
                }
                ResumeThread(h);
            }
            CloseHandle(h);
        } while (Thread32Next(snap, &te));
    CloseHandle(snap);
}
void run(A at, float secs, bool reads, std::string what) {
    for (Hit& h : g_hits) h.arg[0] = 0, h.key = 0, h.rip = 0, h.n = 0, h.his = 0, h.sum = h.abs = 0;
    g_all = 0;
    g_last = *reinterpret_cast<const float*>(at);
    if (!g_veh) g_veh = AddVectoredExceptionHandler(1, onStep);
    g_at = at;
    arm(at, reads);
    for (int i = 0; i < secs * 50 && !g_quit; i++) Sleep(20);
    arm(0, false);
    Sleep(60);
    arm(0, false);
    g_at = 0;
    Sleep(60);
    FILE* f = nullptr;
    _wfopen_s(&f, (dir() + L"SpeedForce\\hw.txt").c_str(), L"w");
    if (!f) return;
    const A base = reinterpret_cast<A>(getGameBase());
    fprintf(f, "# hw %s for %.1f s: %d hits\n", what.c_str(), secs, g_all.load());
    for (Hit& h : g_hits) {
        if (!h.rip) continue;
        fprintf(f, "%llx n=%d his=%d sys=%x sum=%.4f abs=%.4f first=%.5f chain:", static_cast<unsigned long long>(h.rip - base), h.n.load(), h.his.load(), h.sys, h.sum, h.abs, h.first);
        for (int i = 0; i < h.backs; i++) {
            const A s = pclock::siteOf(h.back[i]);
            fprintf(f, " %llx", static_cast<unsigned long long>((s ? s : h.back[i]) - base));
        }
        if (g_wide) fprintf(f, " | at +%x", h.where * 8);
        if (g_exec) fprintf(f, " | args %llx %llx %llx %llx", static_cast<unsigned long long>(h.arg[0]), static_cast<unsigned long long>(h.arg[1]), static_cast<unsigned long long>(h.arg[2]), static_cast<unsigned long long>(h.arg[3]));
        fprintf(f, "\n");
        if (g_exec) for (int k = 0; k < 2; k++) for (int r = 0; r < 0x90; r += 16) {
            const uint32_t* w = reinterpret_cast<const uint32_t*>(h.mem[k] + r);
            const float* v = reinterpret_cast<const float*>(h.mem[k] + r);
            if (w[0] | w[1] | w[2] | w[3]) fprintf(f, "    %s+%02x  %08x %08x %08x %08x  %11.4g %11.4g %11.4g %11.4g\n", k ? "rdx" : "rcx", r, w[0], w[1], w[2], w[3], v[0], v[1], v[2], v[3]);
        }
    }
    fclose(f);
    log("hw: %d hits written", g_all.load());
}
// ---- the game stands still (no tick for six seconds): where is each of its threads? SpeedForce\hang.txt, five times at most
std::atomic<uint64_t> g_beat{0};
Worker g_guard;
void hung(int nth) {
    FILE* f = nullptr;
    _wfopen_s(&f, (dir() + L"SpeedForce\\hang.txt").c_str(), nth == 1 ? L"w" : L"a");
    if (!f) return;
    fprintf(f, "# no tick for %.1f s (number %d)\n", (GetTickCount64() - g_beat.load()) / 1000.0, nth);
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    const DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
    const A base = reinterpret_cast<A>(getGameBase());
    THREADENTRY32 te{sizeof te};
    static CONTEXT c;
    if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
            const HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
            if (!h) continue;
            A v[14] = {}, rip = 0;
            int n = 0;
            if (SuspendThread(h) != DWORD(-1)) {
                c.ContextFlags = CONTEXT_FULL;
                if (GetThreadContext(h, &c)) rip = c.Rip, n = tracer::chainCtx(&c, v, 14);
                ResumeThread(h);
            }
            CloseHandle(h);
            bool game = rip - base < 0x7000000;
            for (int i = 0; i < n; i++) game |= v[i] - base < 0x7000000;
            if (!game) continue;
            fprintf(f, "%lu: %llx <", te.th32ThreadID, static_cast<unsigned long long>(rip - base));
            for (int i = 0; i < n; i++) {
                const A s = pclock::siteOf(v[i]);
                fprintf(f, " %llx", static_cast<unsigned long long>((s ? s : v[i]) - base));
            }
            fprintf(f, "\n");
            fflush(f);
        } while (Thread32Next(snap, &te));
    CloseHandle(snap);
    fclose(f);
    log("hang: no tick for six seconds; where the threads are is in hang.txt");
}
void guard() {
    int n = 0;
    bool told = false;
    while (!g_quit) {
        Sleep(200);
        const uint64_t b = g_beat.load();
        if (!b) continue;
        const bool still = GetTickCount64() - b > 6000;
        if (still && !told && n < 5) told = true, hung(++n);
        if (!still) told = false;
        // tests: a command of ours has faulted and ViceHook has stopped our script; the test script asks for a fresh copy
        else if (DeleteFileW((dir() + L"SpeedForce\\rescue.txt").c_str())) log("rescue asked for: the plugins are loaded again"), logFlush(), requestPluginReload();
    }
}
}  // namespace

void beat() {
    if (!cfg.test) return;
    g_beat = GetTickCount64();
    if (!g_guard.joinable()) g_quit = false, g_guard = std::thread(guard);
}
void command(const char* line) {
    char what[80] = "", r[4] = "";
    float secs = 1;
    int axis = 2;
    if (sscanf_s(line, "%*s %79s %f %d %3s", what, 80, &secs, &axis, r, 4) < 1) return;
    if (g_thread.joinable()) g_thread.join();
    A ped = warp::pedPointer(me());
    const bool exec = what[0] == 'x' && what[1] == ':';  // x:g+HEX: every call of that function
    if (exec) {
        std::memmove(what, what + 2, sizeof what - 2);
        const Ped d = test::firstDummy();
        g_ped = d.valid() ? warp::pedPointer(d) : ped, g_ped28 = g_ped ? *reinterpret_cast<const A*>(g_ped + 0x28) : 0;
    }
    const bool wide = what[0] == 'w' && what[1] == ':';  // w:... 32 bytes from there on
    if (wide) std::memmove(what, what + 2, sizeof what - 2);
    if (what[0] == 'v' && what[1] == ':') {  // v:... his car instead of himself
        const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me(), FALSE);
        ped = v.valid() ? warp::entityPointer(reinterpret_cast<const Ped&>(v)) : 0;
        std::memmove(what, what + 2, sizeof what - 2);
    }
    if (what[0] == 'd' && what[1] == ':') {  // d:... the first test person instead; d:PTR>OFF: behind the pointer at ped+PTR
        const Ped d = test::firstDummy();
        ped = d.valid() ? warp::pedPointer(d) : 0;
        std::memmove(what, what + 2, sizeof what - 2);
    }
    const A inst = ped ? *reinterpret_cast<const A*>(ped + 0x38) & ~A(15) : 0, col = inst ? *reinterpret_cast<const A*>(inst + 0x20) : 0;
    if (!ped || !inst) return log("hw: no body");
    unsigned long long off = 0, off2 = 0, off3 = 0;
    A at = 0;
    const std::string w = what;
    if (w == "vel") at = col + 0xD0 + 4 * axis;
    else if (w == "pos") at = inst + 0x80 + 4 * axis;
    else if (sscanf_s(what, "ped+%llx>%llx>%llx", &off, &off2, &off3) == 3) at = *reinterpret_cast<const A*>(*reinterpret_cast<const A*>(ped + off) + off2) + off3;
    else if (sscanf_s(what, "ped+%llx>%llx", &off, &off2) == 2) at = *reinterpret_cast<const A*>(ped + off) + off2;
    else if (sscanf_s(what, "ped+%llx", &off) == 1) at = ped + off;
    else if (sscanf_s(what, "inst+%llx", &off) == 1) at = inst + off;
    else if (sscanf_s(what, "g+%llx", &off) == 1) at = reinterpret_cast<A>(getGameBase()) + off;
    else if (sscanf_s(what, "col+%llx", &off) == 1) at = col + off;
    else if (sscanf_s(what, "abs+%llx", &off) == 1) at = off;
    if (!at) return;
    if (exec) {  // x:g+HEX,HEX,HEX,HEX
        std::fill(std::begin(g_more), std::end(g_more), A(0));
        const char* q = what;
        for (int i = 1; i < 4 && (q = strchr(q, ',')) != nullptr; i++) g_more[i] = reinterpret_cast<A>(getGameBase()) + strtoull(++q, nullptr, 16);
    }
    log("hw: watching %s (ped %llx, body %llx, collider %llx)", what, static_cast<unsigned long long>(ped), static_cast<unsigned long long>(inst), static_cast<unsigned long long>(col));
    g_quit = false, g_exec = exec, g_wide = wide;
    g_thread = std::thread(run, at, secs, r[0] == 'r', w);
}
void onUnload() {
    g_quit = true;
    if (g_thread.joinable()) g_thread.join();
    if (g_guard.joinable()) g_guard.join();
    if (g_veh) RemoveVectoredExceptionHandler(g_veh);
    g_veh = nullptr;
}
}  // namespace sf::hwwatch
