// SpeedForce - the speedster (0.9.0): the world slows down, Flash does not (user, 2026-12-20).
//
// Two presses of its button (d-pad left; Shift + C twice on the keyboard) while Flash:
//   - while running: the world runs at half speed (INI run_world_speed). Flash keeps his real speed, so against the
//     world he is twice as fast: 300 km/h feel like 600.
//   - while standing: the world crawls at a tenth (stand_world_speed), and Flash walks, jogs and sprints at a person's
//     real pace through it.
// Two presses again: off.
//
// The game's time scale (MISC::SET_TIME_SCALE, held every tick while slowed, as Kerosene's Game Speed does) slows
// everything, the player too. So the movement keeps all its speeds in real time and gives the game velocities divided
// by the scale (movement.cpp, g_ts), and in the slowed world every step is on the carrier. What it can't make up for:
// Flash's own animation runs at the world's pace too (this build has no way to play an animation faster).
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>

#include "audio.h"
#include "common.h"
#include "bind.h"
#include "lang.h"
#include "menu.h"
#include "gfx.h"
#include "movement.h"
#include "pclock.h"
#include "prof.h"
#include "wanted.h"

namespace sf::speedster {
namespace {
int g_mode = Off;
float g_applied = 1.f;  // the time scale the game has now
bool g_held = false;    // the game's time scale is ours at the moment
double g_lastTap = -10;
bool g_toggleAsked = false;
float g_anim = 1.f;     // the factor for the player's animation step
bool g_clock = false;   // this time with the player's own clock

// ---- the watchdog (0.10.0): the world's speed must never stay slow when this mod stops ticking (a menu, a loading
// screen, a fault in the script). The game keeps the script's time scale in one float (game+0x6DD88F4, build 1.0.2.1:
// SET_TIME_SCALE's routine at game+0x3E957B0 writes it, the timer update reads it every frame). A thread of ours
// puts 1.0 there when our tick has not run for a while and the float still holds our value.
constexpr uintptr_t kScaleRva = 0x6DD88F4, kSetScaleRva = 0x3E957B0;
constexpr uint32_t kBuild = 1794606036u;
const uint8_t kSetScaleSig[] = {0x48, 0x83, 0xEC, 0x18, 0xC5, 0xF8, 0x29, 0x34, 0x24, 0x80, 0x3D};
std::atomic<double> g_lastTick{0};
std::atomic<float> g_heldValue{1.f};
std::atomic<bool> g_holding{false}, g_dogQuit{false}, g_dogFired{false};
Worker g_dog;
float* g_scaleSlot = nullptr;
bool g_dogTried = false;

bool guardedRelease(float ours) {
    __try {
        const float cur = *g_scaleSlot;
        if (cur > ours - 0.004f && cur < ours + 0.004f) {
            *g_scaleSlot = 1.0f;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guardedSig(uintptr_t at, const uint8_t* sig, size_t n) {
    __try {
        return std::memcmp(reinterpret_cast<const void*>(at), sig, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void dog() {
    while (!g_dogQuit) {
        Sleep(100);
        if (!g_holding || !g_scaleSlot) continue;
        if (now() - g_lastTick.load() < 1.2) continue;
        if (guardedRelease(g_heldValue.load())) g_dogFired = true, pclock::letGo();
        g_holding = false;
    }
}
void startDog() {
    if (g_dogTried || !cfg.spdWatchdog) return;
    g_dogTried = true;
    const uintptr_t base = reinterpret_cast<uintptr_t>(getGameBase());
    if (getGameVersion() != kBuild || !base || !guardedSig(base + kSetScaleRva, kSetScaleSig, sizeof kSetScaleSig)) {
        log("speedster: no watchdog (another game build)");
        return;
    }
    // the routine's first store goes to the slot: vmovss [rip+disp], xmm0 at +0x12 (C5 FA 11 05 disp32)
    const uint8_t* c = reinterpret_cast<const uint8_t*>(base + kSetScaleRva + 0x12);
    int32_t disp = 0;
    if (!guardedSig(base + kSetScaleRva + 0x12, reinterpret_cast<const uint8_t*>("\xC5\xFA\x11\x05"), 4)) {
        log("speedster: no watchdog (the time scale's place is not where it was read)");
        return;
    }
    std::memcpy(&disp, c + 4, 4);
    if (base + kSetScaleRva + 0x12 + 8 + disp != base + kScaleRva) {
        log("speedster: no watchdog (the time scale's place differs)");
        return;
    }
    g_scaleSlot = reinterpret_cast<float*>(base + kScaleRva);
    g_dogQuit = false;
    g_dog = std::thread(dog);
    log("speedster: watchdog on");
}

// ---- after the slow world the two clocks become one again (1.2.0). The world's jumps ahead to his, and whoever is in the
// middle of a fall then would be done with it at once and stand upright (0.15.0): so it waits until nobody near is falling
// any more. It must not wait longer. While the clocks are apart nobody who has to notice him anew ever sees him: the eyes
// of the game's people note some times on the one clock and some on the other. Until 1.1.0 it waited as long as he had
// stars, so after a slow motion and a change of the figure (or with fresh policemen) the police aimed at him and never
// fired (user, 2026-12-26; measured: 0 shots in 15 s, 271 as soon as the clocks were one).
constexpr float kSettleDist = 120.f;  // m
Ped g_hurt[48]{};
int g_hurtN = 0;
double g_hurtNext = 0, g_calmSince = 0;
void hurt(double t) {
    if (t < g_hurtNext) return;
    g_hurtNext = t + 0.12;
    const Ped p = me();
    if (!p.valid()) return;
    alignas(16) uint64_t buf[8] = {};
    PED::GET_PED_NEARBY_PEDS(p, reinterpret_cast<Any>(buf), -1);
    const uint64_t arr = buf[0];
    const uint64_t n = arr < 0x10000 ? 0 : std::min<uint64_t>(reinterpret_cast<const uint64_t*>(arr)[2], 64);
    for (uint64_t i = 0; i < n; i++) {
        Ped e;
        std::memcpy(&e, reinterpret_cast<const void*>(arr + 40 + i * 16), 16);
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || PED::IS_PED_A_PLAYER(e)) continue;
        if (!PED::IS_PED_RAGDOLL(e) && !PED::IS_PED_DEAD_OR_DYING(e, TRUE) && !TASK::IS_PED_GETTING_UP(e) && ENTITY::GET_ENTITY_HEALTH(e) >= PED::GET_PED_MAX_HEALTH(e)) continue;
        bool known = false;
        for (int k = 0; k < g_hurtN && !known; k++) known = g_hurt[k] == e;
        if (known) continue;
        if (g_hurtN == 48) std::memmove(g_hurt, g_hurt + 1, sizeof(Ped) * 47), g_hurtN--;
        g_hurt[g_hurtN++] = e;
    }
}
constexpr double kSettleMin = 1.2, kSettleCalm = 0.7, kSettleMost = 9.0;  // s after the end; without a fall; at the latest
Ped g_lying[48]{};  // they lay there alive when the clocks became one: their time on the ground was over at once with it
int g_lyingN = 0, g_lyingIn = 0;
bool falling(const Ped& e) {
    if (TASK::IS_PED_GETTING_UP(e)) return true;
    if (!PED::IS_PED_RAGDOLL(e) && !PED::IS_PED_DEAD_OR_DYING(e, TRUE)) return false;
    return ENTITY::GET_ENTITY_SPEED(e) > 0.35f;
}
void lieOn() {  // right after it: who lay there lies on and comes to later, not all of them at once
    if (g_lyingIn <= 0 || --g_lyingIn > 0) return;
    for (int k = 0; k < g_lyingN; k++) {
        const Ped& e = g_lying[k];
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || PED::IS_PED_DEAD_OR_DYING(e, TRUE)) continue;
        TASK::TASK_KNOCKED_OUT(e, 5000 + 700 * (k % 6), FALSE);
    }
}
// Who of the hurt is near: how many are in the middle of a fall; who lies there alive goes into g_lying.
int look(const Vector3& c) {
    int fall = 0;
    g_lyingN = 0;
    for (int k = 0; k < g_hurtN; k++) {
        const Ped& e = g_hurt[k];
        if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) continue;
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        if (std::hypot(q.x - c.x, q.y - c.y) > kSettleDist) continue;
        if (falling(e)) fall++;
        if (PED::IS_PED_RAGDOLL(e) && !PED::IS_PED_DEAD_OR_DYING(e, TRUE)) g_lying[g_lyingN++] = e;
    }
    return fall;
}
// after the slow world: may the clocks become one again?
void settle(double t) {
    static double t0 = 0;
    lieOn();
    if (!pclock::apart()) {
        if (g_mode == Off && g_applied >= 0.999f) g_hurtN = 0;
        t0 = 0;
        return;
    }
    if (t0 == 0) t0 = t, g_calmSince = t;
    hurt(t);
    const Ped p = me();
    if (!p.valid()) return;
    const Vector3 c = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    const int fall = look(c);
    if (fall) g_calmSince = t;
    if (t - t0 < kSettleMost && (t - t0 < kSettleMin || t - g_calmSince < kSettleCalm)) return;
    const int stars = wanted::level();
    log("speedster: %.1f s after the slow world the clocks are one again, %.1f s apart (%d were hurt, %d still falling, %d lie there alive, %d stars)", t - t0, pclock::ahead() / 1000, g_hurtN, fall, g_lyingN, stars);
    pclock::merge();
    if (stars > 0) wanted::keep(stars);  // the police's search would be over with the jump, the stars gone (2026-12-23)
    g_lyingIn = 2;
    g_hurtN = 0;
}

void say(const wchar_t* title, float worldSpeed, bool lit) {
    wchar_t sub[64] = L"";
    if (lit) swprintf(sub, 64, TR("banner.world_at", "world at %d %%"), static_cast<int>(std::lround(worldSpeed * 100)));
    gfx::banner(title, sub, 1.6, lit);
    gfx::pulse(lit ? 0.9f : 0.5f);
}
}  // namespace

void tap(double t) {
    if (!cfg.spdOn) return;
    const double since = t - g_lastTap;
    if (since <= cfg.spdTapWindow && since > 0.05) {
        g_toggleAsked = true;
        g_lastTap = -10;
    } else {
        g_lastTap = t;
    }
}
void untap() { g_lastTap = -10; }
int mode() { return g_mode; }
float scale() { return g_applied; }
float animFactor() { return g_anim; }
bool byClock() {
    if (g_mode != Off) return g_clock;
    return cfg.spdClock && pclock::possible() && !(cfg.spdLevelSpeed && (move::riding() || move::speed() > 7.f));
}

// before the figure changes: everybody has to notice the new one, which nobody can with two clocks (above). At once, however
// many are in the middle of a fall: they lie on.
void oneClock() {
    if (!pclock::apart() && pclock::ahead() < 1) return;
    const Ped p = me();
    if (!p.valid()) return;
    const int fall = look(ENTITY::GET_ENTITY_COORDS(p, FALSE));
    pclock::join();
    if (g_hurtN) log("speedster: %d were hurt, %d were falling, %d lie there alive", g_hurtN, fall, g_lyingN);
    g_lyingIn = 1;
    lieOn();
    g_hurtN = 0;
}
void stop(const char* why) {
    if (g_mode == Off) return;
    log("speedster: off (%s)", why);
    g_mode = Off;
}

void tick(double t, float dt, bool allowed) {
    g_lastTick = now();
    if (g_clock && !pclock::possible()) log("speedster: his own clock is not possible here, the old way takes over"), g_clock = false;
    if (g_dogFired.exchange(false)) {
        log("speedster: the watchdog set the world back to its own speed (no tick for over a second: a menu, a loading screen, or a fault)");
        if (g_mode != Off) stop("the watchdog");
        g_applied = 1.f;
        g_held = false;
    }
    static double nextFaults = 0;
    if (t > nextFaults) {
        nextFaults = t + 5;
        unsigned at = 0;
        if (const int n = pclock::faults(&at)) log("speedster: %d reads of his clock went nowhere and were passed over (last at %x)", n, at);
        int saved = 0;
        if (const int n = pclock::gone(&saved)) log("speedster: %d vanished targets taken out of people's lists, %d of them just in time", n, saved);
    }
    // Right after the change into Flash the game's script our steps come from is being chosen anew, for a fraction of a second. In a
    // world at 0.02 that choice took four seconds with two steps in three missing (2026-12-23): the slow world waits for it.
    static double askedAt = 0;
    if (!g_toggleAsked) askedAt = 0;
    else if (askedAt == 0) askedAt = t;
    const bool choosing = g_toggleAsked && g_mode == Off && allowed && prof::density() < 0.85f && t - askedAt < 2.5;
    if (g_toggleAsked && !choosing) {
        if (t - askedAt > 0.05) log("speedster: waited %.2f s for steady steps", t - askedAt);
        g_toggleAsked = false;
        if (g_mode != Off) {
            stop("two presses");
            say(TR("banner.slow_off", "SLOW MOTION OFF"), 1.f, false);
            audio::slow(false);
        } else if (allowed) {
            g_clock = byClock();
            const bool running = !g_clock && (move::riding() || move::speed() > 7.f);
            g_mode = running ? Run : Stand;
            const float s = running ? cfg.spdRunScale : cfg.spdStandScale;
            log("speedster: on, %s: the world at %.2f", running ? "running" : g_clock ? "on his own clock" : "standing (a walker's pace)", s);
            say(running ? L"SPEEDSTER" : TR("banner.slow_on", "SLOW MOTION"), s, true);
            gfx::flash(0.35f, 1);
            audio::slow(true);
            startDog();
        } else {
            log("speedster: two presses, but not now (only as Flash, on foot and in control)");
            if (!move::active()) notify(TRA("msg.slow_needs", "slow motion: switch the speed mode on first (hold sprint and press %s five times)"), menu::buttonsUtf8(bind::Transform).c_str());
        }
    }
    if (g_mode != Off && (!allowed || !cfg.spdOn)) stop(allowed ? "switched off in the INI" : !move::active() ? "the speed mode is off" : g_clock ? "dead, arrested, loading or a scene" : "no longer Flash on foot");
    float want = g_mode == Run ? cfg.spdRunScale : g_mode == Stand ? cfg.spdStandScale : 1.f;
    float ease = cfg.spdEase;
    // without his own clock a step of less than a millisecond can stop the game (seen at 0.02)
    if (!g_clock && g_mode != Off) want = std::max(want, 0.1f);
    // Measured in the game (2026-12-22): with the world at 0.1 his jumps are as ever (0.38 m against 0.37 m high, the same
    // way far); at 0.05 he no longer leaves the ground from a stand, at 0.02 not from a run either: the steps of the
    // game's physics are too small for it. So for the moment of a jump, a fall or a climb the world runs at 0.1 at least.
    static double airUntil = 0;
    if (g_clock && g_mode != Off && want < 0.1f) {
        static const uint32_t hJump = joaat("INPUT_JUMP");
        const Ped p = me();
        if (p.valid() && !move::riding() && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) &&
            (PAD::IS_CONTROL_PRESSED(0, hJump) || PED::IS_PED_JUMPING(p) || PED::IS_PED_CLIMBING(p) || PED::IS_PED_VAULTING(p) || ENTITY::IS_ENTITY_IN_AIR(p)))
            airUntil = t + 0.35;
        if (t < airUntil) want = 0.1f, ease = std::min(ease, 0.06f);
    }
    // Standing up out of a scene (a bench, the ground, a chair) hangs on the world's time somewhere: 2.5 s took 25 (measured;
    // 242 of the game's systems and all its copies of the step were tried on his clock, 2026-12-22). The game says when he
    // does it, and for that moment the world runs as ever.
    static double outUntil = 0;
    if (cfg.spdSceneOut && g_clock && g_mode != Off) {
        const Ped p = me();
        if (p.valid() && TASK::IS_PED_EXITING_SCENARIO(p, TRUE)) {
            if (t > outUntil) log("speedster: he gets up out of a scene: the world runs normally until he is up");
            outUntil = t + 0.12;
        }
        if (t < outUntil) want = 1.f, ease = std::min(ease, 0.06f);
    }
    // The game puts the parts of the world he has left away only as its own time passes: in the slow world its room for them
    // (gamemem.h) never empties, not even in 40 s of standing still, while at normal speed 2 s are enough (measured
    // 2026-12-28). Full, the game stops itself. So close to that the world runs until there is room again.
    static bool emptying = false;
    if (cfg.roomGuard && g_mode != Off) {
        const float full = move::roomFull();
        if (!emptying && full > cfg.roomWorld) emptying = true, log("speedster: the game's room for the world is %.0f %% full: the world runs at %.2f until it has emptied", full * 100, cfg.roomWorldScale);
        else if (emptying && full < cfg.roomWorld - 0.15f) emptying = false, log("speedster: %.0f %% full: slow motion again", full * 100);
        if (emptying) want = std::max(want, cfg.roomWorldScale), ease = std::min(ease, 0.25f);
    } else emptying = false;
    if (g_applied != want) {
        g_applied += (want - g_applied) * (1.f - std::exp(-std::min(dt, 0.1f) * 3.f / ease));
        if (std::fabs(g_applied - want) < 0.012f * std::min(1.f, want * 10.f)) g_applied = want;
    }
    if (g_applied < 0.999f) {
        MISC::SET_TIME_SCALE(g_applied);
        g_held = true;
        g_heldValue = g_applied;
        g_holding = true;
    } else if (g_held) {
        MISC::SET_TIME_SCALE(1.0f);
        g_held = false;
        g_holding = false;
    }
    // The player's own time: his animation step is the world's divided by the world's speed, so it runs in real
    // time. In the standing mode the game then moves him itself (free), as long as that works on this game build.
    const bool own = cfg.spdOwnTime && warp::usable() && !g_clock;
    const bool free = g_mode == Stand && cfg.spdFree && own;
    g_anim = own && g_applied < 0.999f ? 1.f / std::max(0.02f, g_applied) : 1.f;
    move::setWorld(g_applied, g_mode == Stand && !g_clock, free);
    move::setHandsOff(g_clock && g_mode != Off);
    // (his clock finds its true factor by itself, from the real clock and the world's; this only says that it is wanted)
    if (!pclock::testing()) pclock::set(g_clock && g_applied < 0.999f ? 1.f / g_applied : 1.f);
    if (g_clock && g_mode == Off && g_applied >= 0.999f) g_clock = false;
    if (g_clock) hurt(t);
    settle(t);
    audio::slowAmount(g_mode != Off && cfg.spdHeart ? std::min(1.f, (1.f - g_applied) * 1.6f) : 0.f);
}

void onUnload() {
    g_holding = false;
    g_dogQuit = true;
    if (g_dog.joinable()) g_dog.join();
    g_dogTried = false;
    if (g_held) MISC::SET_TIME_SCALE(1.0f);
    g_held = false;
    g_anim = 1.f;
    g_mode = Off;
    g_applied = 1.f;
    move::setWorld(1.f, false);
    move::setHandsOff(false);
}
}  // namespace sf::speedster
