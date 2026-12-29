// SpeedForce: the script loop, input, the combo, hotkeys and the overlay.
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include "collide.h"
#include "common.h"
#include "audio.h"
#include "fx.h"
#include "gamemem.h"
#include "attack.h"
#include "bind.h"
#include "fist.h"
#include "gait.h"
#include "gfx.h"
#include "hidpad.h"
#include "hurt.h"
#include "knife.h"
#include "lang.h"
#include "menu.h"
#include "movement.h"
#include "gamesound.h"
#include "wall.h"
#include "pose.h"
#include "phase.h"
#include "pclock.h"
#include "rec.h"
#include "prof.h"
#include "arms.h"
#include "police.h"
#include "wanted.h"
#include "slide.h"
#include "swap.h"
#include "steer.h"
#include "test.h"
#include <atomic>

using namespace sf;

namespace {
std::atomic<bool> g_unloading{false};
void* g_veh = nullptr;
LONG CALLBACK onFault(EXCEPTION_POINTERS* x);
}  // namespace

bool g_phaseTest = false;
namespace sf {
void askPhase() { g_phaseTest = true; }
}  // namespace sf

namespace {
HMODULE g_module;

bool g_boostOnR2 = false;  // R2 is held and it is the boost
bool g_aiming = false;
bool g_atkHeld = false;        // the throw's buttons held (it charges on)
bool g_debugAsked, g_pluginReloadAsked, g_modeAsked, g_overlayAsked, g_camAsked;
bool g_standing = false;  // in the speed mode, not moving, no throttle (last tick)
bool g_debug;

// combo: press times inside the window
double g_presses[16];
int g_pressCount;
double g_comboArmedUntil;  // after a first press: keep Y from entering a vehicle for the rest of the window

// overlay
double g_statusUntil, g_flashStart = -10;
double g_countUntil;  // the combo's progress on screen
char g_countText[64];
bool g_statusOn;

float g_kbSteer;
bool g_lastHavePad = true;
double g_sprintSeen = -10;
double g_levelShownAt = -10;    // a level change: shown for a moment
int g_levelShown = 1;

uint32_t hSprint, hJump, hAim, hLookLR, hAttack;
int g_pressSeen = 0;  // see where getting in is called off
double g_lastRowPress = -10, g_noEnterUntil = 0, g_noEnterLog = 0, g_noEnterSince = 0;
bool g_rowInVehicle = false;  // he sat in one at the first press of the row: then nobody pulls him out
bool g_lookSeen = false;
// a control of the game, also while the mod keeps it from the game (SURE: that worked; if not, a disabled one reads 0)
float control(uint32_t hash, bool* sure = nullptr) {
    float v = 0;
    const bool ok = gamemem::control(hash, v);
    if (sure) *sure = ok;
    return ok ? v : PAD::GET_CONTROL_NORMAL(0, hash);
}
// The mouse: the game reads it as raw input and its look control reads 0 here (test 2026-12-20), so whether the player
// moves the mouse comes from a low-level mouse hook on a thread of our own. Only "is it moving", never where to.
std::atomic<unsigned long long> g_mouseMoveMs{0};
HANDLE g_hookThread = nullptr;
DWORD g_hookThreadId = 0;
LRESULT CALLBACK mouseProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && w == WM_MOUSEMOVE) g_mouseMoveMs = GetTickCount64();
    if (code == HC_ACTION) {
        if (w == WM_LBUTTONDOWN) bind::onMouse(VK_LBUTTON);
        if (w == WM_RBUTTONDOWN) bind::onMouse(VK_RBUTTON);
        if (w == WM_MBUTTONDOWN) bind::onMouse(VK_MBUTTON);
        if (w == WM_XBUTTONDOWN) bind::onMouse(HIWORD(reinterpret_cast<const MSLLHOOKSTRUCT*>(l)->mouseData) == 1 ? VK_XBUTTON1 : VK_XBUTTON2);
        menu::mouse(w, l);
    }
    return CallNextHookEx(nullptr, code, w, l);
}
DWORD WINAPI hookThreadMain(LPVOID) {
    HHOOK h = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, nullptr, 0);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
    }
    if (h) UnhookWindowsHookEx(h);
    return 0;
}
void startMouseHook() {
    if (g_hookThread) return;
    g_hookThread = CreateThread(nullptr, 0, hookThreadMain, nullptr, 0, &g_hookThreadId);
}
void stopMouseHook() {
    if (!g_hookThread) return;
    PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0);
    WaitForSingleObject(g_hookThread, 500);
    CloseHandle(g_hookThread);
    g_hookThread = nullptr;
}
float g_padSteer = 0;
int g_lastInputKind = -1;

void onKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    if (menu::onKey(key, wasDownBefore != FALSE, isUpNow != FALSE)) return;  // the settings menu is open: the key is its
    bind::onKey(static_cast<int>(key), isUpNow == FALSE, wasDownBefore != FALSE);
    if (isUpNow || wasDownBefore) return;
    if ((cfg.test || g_debug) && keyHeld(VK_CONTROL)) {  // for whoever builds the mod: only with the debug display on
        if (static_cast<int>(key) == VK_HOME) g_pluginReloadAsked = true;  // Ctrl+Home: reload the plugins (a new build)
        if (static_cast<int>(key) == VK_END) g_modeAsked = true;           // Ctrl+End: carrier / push
        if (static_cast<int>(key) == VK_DELETE) g_overlayAsked = true;     // Ctrl+Del: the effects window off / on
        if (static_cast<int>(key) == VK_F9) g_camAsked = true;             // Ctrl+F9: the speed camera's three states
    }
}

int kindOfStick = 0;
// Gameplay as far as this build can tell: no native says "cutscene" or "menu", so a script camera, a fade, a load or a
// character switch in progress count as not in control. The pause menu stops our frames anyway.
// One line on what the game is doing, for the log.
void logState(const char* why) {
    const Ped p = me();
    const int lead = vh::invoke<int>(0x6BB683FC651CCE47ull, PLAYER::GET_PLAYER_INDEX());  // VI_GET_PLAYER_CHARACTER_HASH
    log("state (%s): ticks on %.0f %% of the frames; Flash %d, speed mode %d; lead hash %08x; saves waiting %x, autosave running %d; gameplay camera %d, "
        "fading %d, loading %d, playing %d, game in front %d, game timer %d",
        why, prof::density() * 100, swap::isFlash(), move::active(), static_cast<unsigned>(lead), swap::heldSaves(), autosaveRunning(),
        CAM::IS_GAMEPLAY_CAM_RENDERING(), CAM::IS_SCREEN_FADING_OUT() || CAM::IS_SCREEN_FADED_OUT(), DLC::GET_IS_LOADING_SCREEN_ACTIVE(),
        PLAYER::IS_PLAYER_PLAYING(PLAYER::GET_PLAYER_INDEX()), gameInFront(), MISC::GET_GAME_TIMER());
    (void)p;
}

bool inControl() {
    const Ped p = me();
    if (!p.valid() || ENTITY::IS_ENTITY_DEAD(p)) return false;
    // VicePeds shows its own follow camera for custom characters (Flash too) and says so in CHARACTERSWAP_FOLLOW_CAMERA:
    // that one is gameplay as well. It follows the gameplay camera's rotation, which steering reads.
    // our own speed camera is gameplay too (it copies the gameplay camera)
    // (a test goes on without it: in the background the game shows another camera)
    if (!(cfg.lab && test::recent()) && !CAM::IS_GAMEPLAY_CAM_RENDERING() && !cam::rendering() && !cam::easingOut() && GetEnvironmentVariableW(L"CHARACTERSWAP_FOLLOW_CAMERA", nullptr, 0) == 0) return false;
    if (CAM::IS_SCREEN_FADING_OUT() || CAM::IS_SCREEN_FADING_IN() || CAM::IS_SCREEN_FADED_OUT()) return false;
    if (DLC::GET_IS_LOADING_SCREEN_ACTIVE() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) return false;
    return true;
}
bool onFootFree() {
    const Ped p = me();
    return PED::IS_PED_ON_FOOT(p) && !PED::GET_VEHICLE_PED_IS_USING(p, FALSE).valid() &&
           !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE);
}

void showStatus(bool on) {
    g_statusOn = on;
    g_statusUntil = now() + 2.5;
    if (cfg.flashEffect) g_flashStart = now();
    fx::onTransform(on);
}

double g_chargeAt = -1;     // a change from standing: the charge-up runs until then
double g_keepRunUntil = 0;  // after changing back at speed: the sprint is held for a moment
double g_nextSpare = 3;     // when the hidden spares (Flash ped, carrier) are next looked after

// The change itself. Phase 4: what the player was doing goes on: the run's direction and speed are taken before the
// change and given to the new ped right after it, and the spares made ahead make the change itself a single call.
// The game made no Flash for us (VicePeds is off, or its character is gone): from then on the speed mode runs as the own
// character, as with swap_character = 0, until the plugin is loaded anew.
bool g_noFlash = false;
bool wantSwap() { return cfg.swapCharacter && !g_noFlash; }

void doToggle() {
    const double t0 = now();
    const Ped before = me();
    const Vector3 v0 = speedVector(before);
    const float camBefore = camYaw();
    if (!move::active()) {
        const float hs0 = std::sqrt(v0.x * v0.x + v0.y * v0.y);
        const float head0 = hs0 > 1.5f ? dirHeading(v0.x, v0.y) : ENTITY::GET_ENTITY_HEADING(before) / kDeg;
        // on: become Flash first (unless already), then the speed mode
        if (wantSwap() && !swap::isFlash()) {
            if (!swap::toFlash()) {
                if (!cfg.fallbackOwn) return;
                g_noFlash = true;
                log("combo: no Flash to be had: the speed mode goes on as the own character (fallback_own)");
                notify("%s", TRA("msg.no_flash", "no Flash character found (VicePeds missing or off): speed mode without the suit"));
            }
        }
        move::start();
        if (cfg.seamless && hs0 > 2.f) move::carry(head0, hs0);
        showStatus(true);
        log("combo: SpeedForce on%s in %.0f ms; was running %.0f km/h; camera %.0f -> %.0f", swap::changedByUs() ? " (we changed the player into Flash)" : "",
            (now() - t0) * 1000, hs0 * 3.6f, camBefore, camYaw());
    } else {
        const float hs0 = move::speed(), head0 = move::heading();
        move::stop("combo");
        if (swap::changedByUs() && !swap::backToOwn()) log("combo: speed mode off, but the change back to the own character failed");
        if (cfg.seamless && hs0 > 2.f && me().valid()) {  // Jason runs on (as fast as he can)
            float dx, dy;
            headingDir(head0, dx, dy);
            ENTITY::SET_ENTITY_HEADING(me(), head0 * kDeg);
            ENTITY::SET_ENTITY_VELOCITY(me(), vec(dx * 7.f, dy * 7.f, 0.f));
            g_keepRunUntil = now() + 0.8;
        }
        showStatus(false);
        log("combo: SpeedForce off in %.0f ms; was running %.0f km/h", (now() - t0) * 1000, hs0 * 3.6f);
    }
    g_nextSpare = now() + 3.0;
}

// Off while he is high up on a wall or in the air: the own character would fall to his death from there. So Flash comes
// down first, and the change happens when he has landed. The combo once more on the way down calls it off.
double g_offAt = -1;
void offWhenDown(double t) {
    if (g_offAt < 0) return;
    if (!move::active()) return g_offAt = -1, move::comeDown(false);
    static double down = -1;
    if (move::highUp()) down = -1;
    else if (down < 0) down = t;
    else if (t - down > 0.15) {
        log("combo: he is down after %.1f s: SpeedForce goes off now", t - g_offAt);
        g_offAt = down = -1;
        move::comeDown(false);
        doToggle();
    }
}

void toggle() {
    if (g_offAt >= 0) {
        g_offAt = -1;
        move::comeDown(false);
        log("combo: off called off, he stays Flash");
        notify("%s", TRA("msg.stays_on", "stays on"));
        return;
    }
    if (move::active() && move::highUp()) {
        g_offAt = now();
        move::comeDown(true);
        log("combo: off, but he is high up: he comes down first");
        notify("%s", TRA("msg.down_first", "he comes down first, then it goes off"));
        return;
    }
    // from standing, the change on is a short charge-up scene first (the effects build up, then the change)
    if (!move::active() && cfg.chargeTime > 0.05f && g_chargeAt < 0) {
        const Vector3 v = speedVector(me());
        if (v.x * v.x + v.y * v.y < 2.f * 2.f) {
            g_chargeAt = now() + cfg.chargeTime;
            audio::charge();
            log("combo: charging up for %.1f s", cfg.chargeTime);
            return;
        }
    }
    doToggle();
}

// The spares: a hidden Flash ped and a carrier, made while nothing else is going on (making one takes a quarter of a
// second in which our script waits), then kept under the player.
void lookAfterSpares(double t) {
    if (t < g_nextSpare) return;
    g_nextSpare = t + 1.0;
    if (!cfg.prepareAhead || move::active() || g_pressCount > 0 || !inControl() || !onFootFree()) return;
    if (wantSwap() && !swap::isFlash() && !swap::changedByUs()) {
        if (!swap::prepared()) swap::prepare();
        else swap::keepPrepared();
    }
    if (!move::prepared()) move::prepare();
    else move::keepPrepared();
}

void showLevel(int l, double t) {
    g_levelShown = l;
    g_levelShownAt = t;
    fx::onLevel(l);
}

void showCount(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_countText, sizeof(g_countText), fmt, ap);
    va_end(ap);
    g_countUntil = now() + 1.6;
}

void nextLevel(double t) {
    const int l = cfg.everyOn ? (move::level() + 1) % 4 : move::level() % 3 + 1;
    move::setLevel(l);
    showLevel(l, t);
}
// The level on a button of its own (as shipped it lies on the combo's: handleSingle above)
bool levelShares(bool pad) {
    const bind::Binding &a = bind::of(bind::Transform), &b = bind::of(bind::Level);
    return pad ? a.pad == b.pad : a.keys.key == b.keys.key && a.keys.hold == b.keys.hold;
}
bool g_lastByPad = true;
// A lone press in the speed mode is the level (1 -> 2 -> 3 -> 1), but only once single_press_delay has passed without
// another press: the presses of the on/off combo must not change the level on their way.
void handleSingle(double t) {
    if (!cfg.levels || !move::active() || g_pressCount != 1) return;
    if (t - g_presses[0] < cfg.singlePressDelay) return;
    g_pressCount = 0;
    g_countUntil = 0;
    if (!onFootFree()) return;  // the press got him into a car, or out of one
    if (levelShares(g_lastByPad)) nextLevel(t);
}


void handleLevelKey(double t) {
    if (!cfg.levels || !move::active() || !onFootFree()) return;
    if ((bind::padPresses(bind::Level) && !levelShares(true)) || (bind::keyPresses(bind::Level) && !levelShares(false))) nextLevel(t);
}

void handleCombo(double t, bool padPress, int keyPresses, bool sprint) {
    const int presses = (padPress ? 1 : 0) + keyPresses;
    if (presses) g_lastByPad = padPress;
    for (int i = 0; i < presses; i++) {
        if (cfg.requireSprint && !sprint) {
            g_pressCount = 0;
            // (said only to someone who seems to mean it: the same button gets him into cars)
            static double at = -10;
            static int row = 0;
            row = t - at < 0.7 ? row + 1 : 1, at = t;
            if (row >= 3) {
                showCount("%s", TRA("msg.hold_sprint", "SpeedForce: hold sprint as well"));
                fx::onCombo(0, cfg.comboPresses);
            }
            log("combo: press ignored, sprint not held");
            continue;
        }
        // drop presses that fell out of the window
        int k = 0;
        for (int j = 0; j < g_pressCount; j++)
            if (t - g_presses[j] <= cfg.comboWindow) g_presses[k++] = g_presses[j];
        g_pressCount = k;
        if (g_pressCount < 16) g_presses[g_pressCount++] = t;
        g_comboArmedUntil = t + cfg.comboWindow;
        // in the speed mode the first press may be a level change: no counter for it
        if (!(cfg.levels && move::active() && g_pressCount == 1)) {
            showCount("SpeedForce %d/%d", g_pressCount, cfg.comboPresses);
            fx::onCombo(g_pressCount, cfg.comboPresses);
        }
        if (g_pressCount >= cfg.comboPresses) {
            g_countUntil = 0;
            g_pressCount = 0;
            g_comboArmedUntil = 0;
            if (!inControl()) {
                log("combo: ignored, not in control: gameplay cam %d, follow cam %d, fading %d%d%d, loading %d, switch %d",
                    CAM::IS_GAMEPLAY_CAM_RENDERING(), GetEnvironmentVariableW(L"CHARACTERSWAP_FOLLOW_CAMERA", nullptr, 0) != 0,
                    CAM::IS_SCREEN_FADING_OUT(), CAM::IS_SCREEN_FADING_IN(), CAM::IS_SCREEN_FADED_OUT(),
                    DLC::GET_IS_LOADING_SCREEN_ACTIVE(), STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS());
                notify("%s", TRA("msg.not_now", "not possible right now (cutscene, fade or loading)"));
                continue;
            }
            const Ped p = me();
            if (PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) && (g_rowInVehicle || g_pressSeen < 3)) {
                notify("%s", TRA("msg.not_in_vehicle", "not in a vehicle"));
                continue;
            }
            if (!onFootFree() && !PED::_IS_PED_CLIMBING_LADDER(p) && !PED::IS_PED_CLIMBING(p) && !PED::IS_PED_VAULTING(p) && !PED::IS_PED_RAGDOLL(p)) {
                log("combo: still on his way into a vehicle at the last press: called off");
                TASK::CLEAR_PED_TASKS(p, TRUE, FALSE);
            }
            toggle();
        }
    }
}

void drawOverlay(double t) {
    // the change: a short orange flash over the whole screen
    const bool own = fx::overlay();  // then the own overlay shows all of this, and better
    const double fa = t - g_flashStart;
    if (!own && fa >= 0 && fa < 0.35) {
        const uint32_t alpha = static_cast<uint32_t>(170.0 * (1.0 - fa / 0.35));
        drawRect(0.f, 0.f, 1.f, 1.f, (g_statusOn ? 0xFFB020u : 0xFFE6A0u) << 8 | (alpha & 0xFF));
    }
    if (!own && t < g_statusUntil) {
        const char* text = g_statusOn ? TRA("hud.on_short", "SpeedForce ON") : TRA("hud.off_short", "SpeedForce OFF");
        const float size = 0.026f;
        const float w = getTextWidth(text, size);
        drawRect(cfg.statusX - 0.004f, cfg.statusY - 0.004f, (w > 0 ? w : 0.12f) + 0.008f, size + 0.010f, 0x000000A0);
        drawText(text, cfg.statusX, cfg.statusY, size, g_statusOn ? 0xFFC040FF : 0xD0D0D0FF, 0);
    }
    if (!own && move::active() && t - g_levelShownAt < 1.8) {
        char text[32];
        if (g_levelShown < 1) snprintf(text, sizeof(text), "%s  -  %.0f km/h", TRA("hud.everyday", "EVERYDAY"), move::limitOf(0));
        else snprintf(text, sizeof(text), "LEVEL %d  -  %.0f km/h", g_levelShown, move::limitOf(g_levelShown));
        const float size = 0.030f;
        const float w = getTextWidth(text, size);
        drawRect(0.5f - (w > 0 ? w : 0.2f) * 0.5f - 0.008f, 0.16f - 0.006f, (w > 0 ? w : 0.2f) + 0.016f, size + 0.014f, 0x000000A0);
        drawText(text, 0.5f, 0.16f, size, 0xFFC040FF, 1);
    }
    if (!own && t < g_countUntil) {
        const float size = 0.024f;
        const float w = getTextWidth(g_countText, size);
        const float y = cfg.statusY + 0.04f;
        drawRect(cfg.statusX - 0.004f, y - 0.004f, (w > 0 ? w : 0.15f) + 0.008f, size + 0.010f, 0x000000A0);
        drawText(g_countText, cfg.statusX, y, size, 0xFFC040FF, 0);
    }
    if (g_debug) {
        const move::Debug& d = move::debug();
        char l[8][160];
        snprintf(l[0], 160, "SpeedForce %s  %s  %s  input: %s", kVersion, move::active() ? "ON" : "OFF", swap::isFlash() ? "Flash" : "not Flash", bind::source());
        snprintf(l[1], 160, "L%d  %.0f km/h  real %.0f  (wanted %.0f, limit %.0f)  %s", move::level(), d.kmh, d.realKmh, d.cmdKmh, move::limit() * 3.6f,
                 move::carrierMode() ? (move::riding() ? "carrier: runs" : "carrier: ready") : "mode: push");
        snprintf(l[2], 160, "heading %.0f  wanted %.0f  camera %.0f  figure %.0f", d.runHeading, d.wantHeading, d.camHeading, d.pedHeading);
        snprintf(l[3], 160, "throttle %.2f  steering %.2f  grip %.0f deg/s", d.throttle, d.steer, d.grip);
        snprintf(l[4], 160, "ground %s  air under his feet %.2f m  anim %c%s", d.air ? "NO" : "yes", d.feet, d.anim, d.snapping ? "  (pulled down)" : "");
        if (d.obstDist >= 0) snprintf(l[5], 160, "obstacle %c at %.1f m", d.obstKind, d.obstDist);
        else snprintf(l[5], 160, "obstacle: none");
        snprintf(l[6], 160, "FPS %.0f  ticks %d of %d frames  steps %.1f/s  camera %.0f%% FOV %.0f", d.fps, d.ticks, d.frames, d.steps, d.camK * 100.f, d.camFov);
        snprintf(l[7], 160, "Ctrl+Del effects window  Ctrl+F9 camera  Ctrl+End mode  Ctrl+Home reload plugins");
        drawRect(0.010f, 0.010f, 0.30f, 0.205f, 0x000000A8);
        for (int i = 0; i < 8; i++) drawText(l[i], 0.016f, 0.016f + i * 0.024f, 0.020f, i == 0 ? 0xFFC040FF : 0xFFFFFFFF, 0);
    }
}

void scriptMain() {
    startMouseHook();
    loadConfig();
    steer::loadMiddle();
    fx::init();
    audio::init();
    if (cfg.spdOn && cfg.spdHid) hidpad::start();
    g_debug = cfg.debugOverlay;
    hSprint = joaat("INPUT_SPRINT");
    hJump = joaat("INPUT_JUMP");
    hAim = joaat("INPUT_AIM");
    hAttack = joaat("INPUT_ATTACK");
    hLookLR = joaat("INPUT_LOOK_LR");
    {
        char build[80] = "";
        getGameBuildName(build, sizeof(build));
        log("SpeedForce %s started; game %s, ViceHook %06x, CHANGE_PLAYER_PED %s", kVersion, build, getHookVersion(),
            swap::available() ? "found" : "MISSING");
        if (cfg.test) g_veh = AddVectoredExceptionHandler(1, onFault);
    }
    swap::recall();
    // (0.14.2) loaded anew while he is Flash through us: the speed mode comes back by itself. Before, he looked like Flash with
    // everything switched off (no weapon wheel, no attacks) until the combo was pressed again.
    bool resume = swap::changedByUs();
    double last = now();
    for (;;) {
        const double t = now();
        hwwatch::beat();
        gamesound::tick(now());
        collide::tick(t);
        if (cfg.test) collide::pending(), collide::referee(t);
        // the time since our last tick, not one frame's: ticks skip frames, and steering and speed are integrated over it
        float dt = static_cast<float>(t - last);
        last = t;
        prof::begin(t, move::active(), g_standing);
        {  // what the game is doing when our ticks turn sparse or dense again
            static int was = -1;
            const float d = prof::density();
            const int is = d < 0.6f ? 0 : d > 0.85f ? 1 : was;
            if (is != was && was >= 0) logState(is ? "ticks dense again" : "ticks turned sparse");
            was = is;
        }
        if (prof::bare()) {  // the self-test's last step: a tick that does nothing (but keep the game's saves waiting)
            swap::keepHold();
            prof::end();
            WAIT(0);
            continue;
        }

        // ---- input
        if (cfg.test) test::dsTick(t);
        VhPad pad{};
        bool havePad = getPadState(&pad) != FALSE;
        if (havePad && cfg.test) test::padInto(pad);  // (a test plays the pad: this way as well)
        if (cfg.test) {  // buttons a test holds
            const WORD tb = test::padHeld();
            if (tb) {
                if (!havePad) pad = VhPad{};
                havePad = true, pad.buttons |= tb;
            }
        }
        bind::tick(t, pad, havePad);
        // the settings menu: while it is open (and a moment after) no press counts for anything else
        const bool menuBlocks = menu::tick(t) || menu::blocking();
        if (menuBlocks) bind::drop();
        const bool front = gameInFront() || test::recent();  // (tests run with the game in the background)
        const int padCombo = bind::padPresses(bind::Transform), keyCombo = bind::keyPresses(bind::Transform);
        if (havePad != g_lastHavePad) {
            log("pad: ViceHook %s", havePad ? "reads a pad" : "reads no pad");
            g_lastHavePad = havePad;
        }
        if (padCombo || keyCombo)
            log("combo press: pad %d (%s), keyboard %d; sprint: control %d, Shift %d, pad A %d, ped %d", padCombo, bind::source(), keyCombo, PAD::IS_CONTROL_PRESSED(0, hSprint),
                keyHeld(VK_SHIFT), (bind::down() & bind::kA) != 0, me().valid() && TASK::IS_PED_SPRINTING(me()));

        const bool ctlSprint = PAD::IS_CONTROL_PRESSED(0, hSprint) != FALSE;
        const bool sprintNow = ctlSprint || keyHeld(VK_SHIFT) || (bind::down() & bind::kA) ||
                               (me().valid() && (TASK::IS_PED_SPRINTING(me()) || TASK::IS_PED_RUNNING(me())));
        if (sprintNow) g_sprintSeen = t;
        // with a pad the sprint control reads on and off from frame to frame (test, 2026-12-20): sprinting in the last
        // 0.7 s counts, and so does the speed mode itself (to turn it off again)
        const bool sprint = t - g_sprintSeen < 0.7 || move::active();
        prof::lap(prof::pInput);
        // presses in a row with sprint held, counted here because handleCombo starts again at the fifth
        if (padCombo && (sprint || !cfg.requireSprint)) {
            if (t - g_lastRowPress > cfg.comboWindow) g_pressSeen = 0;
            if (g_pressSeen == 0) g_rowInVehicle = me().valid() && PED::IS_PED_IN_ANY_VEHICLE(me(), FALSE, FALSE, FALSE);
            g_pressSeen++, g_lastRowPress = t;
            if (g_pressSeen >= 3 && !g_rowInVehicle) g_noEnterUntil = t + 1.0;
        } else if (padCombo) g_pressSeen = 0, g_noEnterUntil = 0;  // a press without the sprint is "get in" and nothing else
        handleCombo(t, padCombo, keyCombo, sprint);
        handleLevelKey(t);
        // Triangle is "get in" as well: near a parked car the first press sent him to its door, and the fifth found him
        // "in a vehicle" (pad run, 2026-12-22). The button can't be kept from the game (its next presses would not reach us
        // either), so from the third press until a second after the last one, his getting in is called off each time. (Not from the
        // second: whoever runs to a car presses twice out of impatience, and wants to get in.)
        if (t < g_noEnterUntil) {
            const Ped ep = me();
            // (never on a ladder or while he climbs: he would fall)
            if (ep.valid() && !ENTITY::IS_ENTITY_DEAD(ep) && !onFootFree() &&
                !PED::_IS_PED_CLIMBING_LADDER(ep) && !PED::IS_PED_CLIMBING(ep) && !PED::IS_PED_VAULTING(ep) && !PED::IS_PED_RAGDOLL(ep)) {
                if (t >= g_noEnterLog)
                    g_noEnterLog = t + 1.0, log("combo: he was on his way into a vehicle (on foot %d, using %d), called off", PED::IS_PED_ON_FOOT(ep),
                                                PED::GET_VEHICLE_PED_IS_USING(ep, FALSE).valid());
                // At the car's door already, he is not to be stopped softly: he sat in it a second later (test 2026-12-22 13:21).
                if (g_noEnterSince == 0) g_noEnterSince = t;
                if (t - g_noEnterSince > 0.15) {
                    TASK::CLEAR_PED_TASKS_IMMEDIATELY(ep, FALSE, FALSE);
                    log("combo: he kept getting in: taken off the vehicle at once");
                    g_noEnterSince = 0;
                } else TASK::CLEAR_PED_TASKS(ep, TRUE, FALSE);
            } else g_noEnterSince = 0;
        } else g_noEnterSince = 0;
        offWhenDown(t);
        handleSingle(t);
        const Ped sp = me();
        const bool slowWorld = speedster::mode() != speedster::Off;
        {   // ---- the lightning fist
            fist::Input fi;
            if (!menuBlocks && front) {
                fi.dpadRight = bind::padPresses(bind::Fist) > 0;
                fi.mouseRight = bind::keyPresses(bind::Fist) > 0;
                fi.wheelHeld = bind::held(bind::Wheel);
                fi.pad = bind::rightStick(fi.rx, fi.ry);
            }
            fist::tick(fi, t, dt);
        }
        const bool wheel = fist::wheelOpen();
        {   // ---- its attacks, and the boost
            const float l2 = bind::lt(), r2 = bind::rt();
            const bool lmb = keyHeld(VK_LBUTTON), rmb = keyHeld(VK_RBUTTON);
            if (l2 > 0.12f || r2 > 0.12f || lmb || rmb) fist::trigger(t);
            const bool use = fist::active() && cfg.atkOn && !menuBlocks && !wheel && front;
            const bool both = !menuBlocks && bind::held(bind::Bolt);
            static bool wasBoth = false, wantBolt = false;
            static const bind::Act act[3] = {bind::Punch, bind::Vibe, bind::Combo};
            static const attack::Kind kind[3] = {attack::Punch, attack::Vibe, attack::Combo};
            // (0.14.3) a press while an attack still runs waits for its end
            static int queued = -1;
            static double queuedAt = -9;
            bool any = false;
            for (int i = 0; i < 3; i++) {
                if (!bind::presses(act[i])) continue;
                any = true;
                log("attack: number %d pressed (pad %d, keyboard %d), R2 at %.2f, L2 at %.2f, fist %d, attack running %d", i + 1, bind::padPresses(act[i]), bind::keyPresses(act[i]), r2, l2, use, attack::busy());
                if (use) queued = i, queuedAt = t;
            }
            if (!use || t - queuedAt > 0.9) queued = -1;
            // the attacks' buttons without the lightning fist: say why nothing happens
            static double hintAt = -99;
            if (any && !use && cfg.atkOn && cfg.fistOn && move::active() && !fist::active() && !wheel && !menuBlocks && front && t - hintAt > 6) {
                hintAt = t;
                log("attack: buttons pressed, but the lightning fist is not in his hand");
                if (fist::selected()) notify("%s", TRA("msg.gun_in_hand", "there is a weapon in your hand: pick the fist in the weapon wheel, then the attacks work"));
                else notify(TRA("msg.need_fist", "attacks need the Lightning Fist: weapon wheel, fist, %s"), menu::buttonsUtf8(bind::Fist).c_str());
            }
            // (R2 with the D-pad is an attack's: without the lightning fist it does nothing, and does not bring out the phone, which would then
            // take the D-pad and A for itself)
            if (!use && r2 > 0.4f && cfg.atkOn && cfg.fistOn && move::active()) PAD::DISABLE_CONTROL_ACTION(0, joaat("INPUT_PHONE"), TRUE);
            g_atkHeld = both;
            {   // ---- the boost: a walker until its button is held. With a gun in his hand R2 stays its trigger while he aims
                // or stands; on the move it is the boost (a pull that began as one stays one until R2 or the run ends)
                int mode = 0;
                // (1.0.0: in the slowed world it is there whatever the setting: there he walks by himself)
                if ((cfg.boostOn || (slowWorld && speedster::byClock())) && move::active()) {
                    const bool armed = move::armed(), onR2 = (bind::of(bind::Boost).pad & bind::kRT) != 0;
                    static bool running = false;
                    float mx = 0, my = 0;
                    bind::leftStick(mx, my);
                    const bool aims = l2 > 0.4f || keyHeld(VK_RBUTTON), held = bind::padHeld(bind::Boost);
                    running = held && !aims && std::hypot(mx, my) > (running ? 0.15f : 0.4f);
                    const bool pad = held && !(onR2 && (aims || (armed && !running)));
                    mode = !menuBlocks && (pad || bind::keysHeld(bind::Boost) || slide::on()) ? 2 : 1;  // (he slides on when the button is let go)
                    if (onR2 && (armed ? pad : r2 > 0.05f)) {
                        static const uint32_t blows[] = {joaat("INPUT_ATTACK"), joaat("INPUT_ATTACK2"), joaat("INPUT_MELEE_ATTACK"), joaat("INPUT_MELEE_ATTACK_LIGHT"), joaat("INPUT_MELEE_ATTACK_HEAVY")};
                        for (uint32_t h : blows) PAD::DISABLE_CONTROL_ACTION(0, h, TRUE);
                    }
                }
                if (mode != move::boost()) log("boost: %s", mode == 2 ? "on" : mode == 1 ? "he walks" : "off");
                move::setBoost(mode);
                g_boostOnR2 = mode == 2 && (bind::of(bind::Boost).pad & bind::kRT) && bind::padHeld(bind::Boost);
            }
            if (use) {
                if (queued >= 0 && attack::start(kind[queued], t)) queued = -1;
                // (both triggers in the last moments of another attack: it is thrown as soon as that is over, while they are held)
                if (both && !wasBoth) wantBolt = true;
                if (!both) wantBolt = false;
                if (queued < 0 && wantBolt && attack::start(attack::Bolt, t)) wantBolt = false;
                // the plain blow and the phone are not to come as well
                static const uint32_t off[] = {joaat("INPUT_ATTACK"), joaat("INPUT_ATTACK2"), joaat("INPUT_MELEE_ATTACK"), joaat("INPUT_MELEE_ATTACK_LIGHT"), joaat("INPUT_MELEE_ATTACK_HEAVY"),
                                               joaat("INPUT_MELEE_GRAPPLE"), joaat("INPUT_MELEE_GRAPPLE_ATTACK"), joaat("INPUT_MELEE_BLOCK"), joaat("INPUT_MELEE_COUNTER")};
                for (uint32_t h : off) PAD::DISABLE_CONTROL_ACTION(0, h, TRUE);
                PAD::DISABLE_CONTROL_ACTION(0, hAim, TRUE);  // aiming with bare hands draws a gun (0.14.4)
                if (r2 > 0.4f || lmb) PAD::DISABLE_CONTROL_ACTION(0, joaat("INPUT_PHONE"), TRUE);
                for (const bind::Act a : act) bind::blockKeys(a);
            }
            wasBoth = both;
        }
        {   // ---- the knife attack: one press; when the slow motion lies on the same button twice, it waits whether a second one comes
            static double padAt = -9;
            const bool ready = cfg.knifeOn && cfg.atkOn && move::active() && !menuBlocks && !wheel && front;
            const bool shared = cfg.spdOn && bind::of(bind::Slow).pad == bind::of(bind::Knife).pad;
            bool go = ready && bind::keyPresses(bind::Knife) > 0;
            if (bind::padPresses(bind::Knife)) {
                if (!shared) go = go || ready;
                else padAt = padAt > 0 ? -9 : t;  // (the second one of two: the slow motion's)
            }
            if (padAt > 0 && t - padAt > std::min(0.28, cfg.spdTapWindow * 0.8)) {
                go = go || ready;
                padAt = -9;
            }
            if (!ready) padAt = -9;
            if (go && attack::start(attack::Knife, t)) speedster::untap();
        }
        {  // ---- the speedster: two presses of its button while Flash
            if (cfg.spdOn && front && !wheel) {
                const int padTaps = bind::padPresses(bind::Slow), keyTaps = bind::keyPresses(bind::Slow);
                if (padTaps || keyTaps) log("speedster press: pad %d (%s), keyboard %d; Flash %d, %.0f km/h", padTaps, bind::source(), keyTaps, move::active(), move::speed() * 3.6f);
                for (int i = 0; i < padTaps + keyTaps && i < 2; i++) speedster::tap(t + i * 0.06);
            }
            // out of control for a moment (a camera blend) doesn't end it: only 3 s of it do
            static double lastControl = 0;
            if (inControl()) lastControl = t;
            // On his own clock (0.12.0) he may do anything, drive too; it ends with a scene of the game (another camera for
            // long: things he does have their own for a moment), a fade, loading, a change of character, death, arrest.
            bool allowed = move::active() && sp.valid() && !ENTITY::IS_ENTITY_DEAD(sp) && !TASK::IS_PED_BEING_ARRESTED(sp);
            if (speedster::byClock())
                allowed = allowed && t - lastControl < 12.0 && !CAM::IS_SCREEN_FADING_OUT() && !CAM::IS_SCREEN_FADED_OUT() && !DLC::GET_IS_LOADING_SCREEN_ACTIVE() &&
                          !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS();
            else allowed = allowed && t - lastControl < 3.0 && !PED::IS_PED_IN_ANY_VEHICLE(sp, FALSE, FALSE, FALSE);
            speedster::tick(t, dt, allowed);
            phase::tick(sp, t, dt, (bind::presses(bind::Vibrate) > 0 && front && !wheel) || g_phaseTest, bind::padHeld(bind::Vibrate));
            g_phaseTest = false;
            if (cfg.test) lab::tick(t);
            {   // The player's own time (timewarp.cpp): what his animation's time step is multiplied by. In the slow
                // world that is 1 / the world's speed (his animation in real time); on the carrier at speed the arms
                // and legs get faster with the speed on top (the player, 2026-12-20: they move too slowly).
                float af = speedster::animFactor();
                if (cfg.legRate && move::active() && move::riding() && !move::freeMode()) {
                    const float top = std::max(cfg.legRateFromKmh + 50.f, cfg.levels ? cfg.levelKmh[2] : cfg.maxSpeedKmh);
                    const float k = clampf((move::speed() * 3.6f - cfg.legRateFromKmh) / (top - cfg.legRateFromKmh), 0.f, 1.f);
                    af *= 1.f + (cfg.legRateMax - 1.f) * k;
                }
                if (cfg.test && lab::warpOverride() > 0.f) af = lab::warpOverride();
                warp::set(af);
                warp::tick(sp, t);
                pclock::tick(sp, t);
            }
        }
        if (g_chargeAt > 0 && t >= g_chargeAt) {
            g_chargeAt = -1;
            if (inControl() && onFootFree() && !move::active()) doToggle();
            else {
                const Ped p = me();
                log("combo: the change after the charge-up was refused: ped %d dead %d, gameplay camera %d, fading %d %d %d, loading %d, switch %d, on foot %d, in vehicle %d",
                    p.valid(), p.valid() && ENTITY::IS_ENTITY_DEAD(p), CAM::IS_GAMEPLAY_CAM_RENDERING(), CAM::IS_SCREEN_FADING_OUT(), CAM::IS_SCREEN_FADING_IN(),
                    CAM::IS_SCREEN_FADED_OUT(), DLC::GET_IS_LOADING_SCREEN_ACTIVE(), STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS(), p.valid() && PED::IS_PED_ON_FOOT(p),
                    p.valid() && PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE));
            }
        }
        if (t < g_keepRunUntil && !move::active()) PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, hSprint, 1.0f);
        if (!prof::skip(prof::pSpares)) lookAfterSpares(t);
        prof::lap(prof::pSpares);
        bind::blockKeys(bind::Transform), bind::blockKeys(bind::Level), bind::blockKeys(bind::Slow);
        if (cfg.phaseOn && (speedster::mode() != speedster::Off || (cfg.phaseAlways && move::active()))) bind::blockKeys(bind::Vibrate);
        if (move::active()) {
            if (cfg.knifeOn && cfg.atkOn) bind::blockKeys(bind::Knife), bind::keepFromGame(bind::Knife);
            bind::blockKeys(bind::Boost);
            if (cfg.slideOn && move::riding() && (slide::on() || move::speed() * 3.6f >= cfg.slideMinKmh)) bind::blockKeys(bind::Slide), bind::keepFromGame(bind::Slide);
        }
        if (bind::presses(bind::Reload)) {
            loadConfig();
            cam::resetOverride();
            fx::applyConfig();
            notify("%s", TRA("msg.ini", "settings file loaded again"));
        }
        if (bind::presses(bind::Debug)) g_debugAsked = true;
        if (g_pluginReloadAsked) {
            g_pluginReloadAsked = false;
            log("Ctrl+Home: reloading the plugins");
            requestPluginReload();
        }
        if (g_overlayAsked) {
            g_overlayAsked = false;
            cfg.fxOverlay = !cfg.fxOverlay;
            fx::applyConfig();
            log("Ctrl+Del: effects window %s", cfg.fxOverlay ? "on" : "off");
            notify("Effects window: %s", cfg.fxOverlay ? "on" : "off");
        }
        if (g_camAsked) {
            g_camAsked = false;
            notify("Speed camera: %s", cam::cycle());
        }
        if (g_modeAsked) {
            g_modeAsked = false;
            move::setCarrierMode(!move::carrierMode());
            notify("Mode: %s", move::carrierMode() ? "carrier" : "push (old)");
        }
        if (g_debugAsked) {
            g_debugAsked = false;
            g_debug = !g_debug;
        }

        learnCamUnits();
        test::tick(t);
        move::roomTick(t);

        // ---- the change and the speed mode
        wanted::tick(t);
        knife::tick(t);
        police::tick(t);
        hurt::god(t);
        hurt::stand(t, inControl());
        arms::tick(t);
        if (swap::watch() && move::active()) move::stop("the game switched the player");
        static bool toldVersion = false;
        if (!toldVersion && t > 1.0 && inControl()) toldVersion = true, notify(TRA("msg.loaded", "%s loaded"), kVersion);
        if (resume && move::active()) resume = false;
        if (resume && t > 1.5 && inControl() && onFootFree()) {
            resume = false;
            if (swap::changedByUs() && swap::isFlash()) log("combo: still Flash after the reload: the speed mode comes back"), doToggle();
        }
        if (move::active()) {
            // VicePeds (or anything) turned Flash back into Jason while the speed mode was on only for Flash
            if (wantSwap() && !swap::isFlash() && me().valid() && inControl()) {
                move::stop("no longer Flash");
                showStatus(false);
            }
        }
        if (move::active() && inControl()) {
            move::Input in;
            float lx, ly;
            bind::leftStick(lx, ly);
            const float lt = bind::lt();
            const bool w = keyHeld('W'), s = keyHeld('S'), a = keyHeld('A'), d = keyHeld('D');
            // The keyboard: WASD held. The game reports keyboard and mouse as "not in use" here, and its move controls
            // carry WASD too, so A/D used to steer twice (once ramped, once as a "stick" at full at once): the
            // sideways jump the player felt on A/D (2026-12-20). With WASD held no stick counts.
            const bool keys = w || s || a || d;
            const int way = bind::way();  // 1 ViceHook's pad, 2 the pad itself, 3 the game's controls
            const int kind = keys ? 1 : way == 1 ? 0 : way == 2 ? 3 : 2;
            if (kind != g_lastInputKind) {
                log("input: %s", kind == 0 ? "pad read by ViceHook" : kind == 1 ? "keyboard and mouse" : kind == 3 ? "pad read from the pad itself (HID)" : "pad through the game's controls");
                g_lastInputKind = kind;
            }
            // The stick by its direction, not its x: a thumb is never quite straight, and every bit of x steered (the
            // user, 2026-12-20). Within pad_steer_dead degrees of straight ahead it doesn't steer at all; beyond, it
            // steers along a curve. It brakes only when pulled clearly back. All of that in steer.cpp.
            if (test::stick(lx, ly)) kindOfStick = 0;
            else kindOfStick = way == 2 ? 0 : way == 1 ? 1 : 2;
            const steer::Out so = steer::stick(keys ? 0.f : lx, keys ? 0.f : ly, kindOfStick, move::speed(), dt, t);
            const float padSteer = so.steer, padThrottle = so.throttle;
            const bool padBrake = so.brake;
            in.throttle = std::max(w ? 1.f : 0.f, padThrottle);
            in.brakeSoft = s || padBrake;
            in.brakeHard = bind::keysHeld(bind::Brake) || (bind::of(bind::Brake).pad == bind::kLT ? lt > cfg.padBrakeTrigger : bind::padHeld(bind::Brake));
            // A/D build up over steer_ramp seconds: a tap is a small turn, a hold a full one
            const float kbTarget = (d ? 1.f : 0.f) - (a ? 1.f : 0.f);
            const float step = dt / cfg.steerRamp;
            if (kbTarget == 0.f) g_kbSteer = 0.f;
            else g_kbSteer = clampf(g_kbSteer + clampf(kbTarget - g_kbSteer, -step, step), -1.f, 1.f);
            g_padSteer = padSteer;  // (0.12.0) smoothed already, and only its tremor: no more waiting for the ramp
            in.steer = clampf(g_kbSteer + g_padSteer, -1.f, 1.f);
            // Whether the player turns the camera: only then does a camera turn steer. The game's camera also swings
            // behind the runner by itself, and taking that as steering pulled the run around (user, 2026-12-20).
            float look = std::fabs(PAD::GET_CONTROL_NORMAL(0, hLookLR));  // the right stick (readable: 2026-12-20)
            if (look > 0.f && !g_lookSeen) {
                g_lookSeen = true;
                log("input: the camera control is readable (%.2f)", look);
            }
            if (look < 0.15f) look = 0.f;  // a resting stick's noise isn't a camera turn
            if (gameInFront() && GetTickCount64() - g_mouseMoveMs.load() < 120) look = 1.f;
            in.look = look;
            in.jump = PAD::IS_CONTROL_PRESSED(0, hJump) != FALSE || keyHeld(VK_SPACE);
            {   // (1.2.0) While he runs the game does not get its jump (ours takes its place), and then its jump control reads as let go for
                // us too: only the Space bar jumped, never a pad (measured 2026-12-27). So the pad's own button counts: A, or X when the
                // pad layout chosen in the game jumps with that one (seen while he stands or walks, where the game still has it).
                static uint32_t jumpBit = bind::kA;
                const uint32_t face = bind::down() & (bind::kA | bind::kX);
                if (in.jump && !keyHeld(VK_SPACE) && (face == bind::kA || face == bind::kX)) jumpBit = face;
                if ((face & jumpBit) && front && !menuBlocks && !wheel) in.jump = true;
            }
            // With a pad its own A or L3 says it (which of the two sprints depends on the pad layout chosen in the game). (The game's
            // sprint control is pushed by us while he sprints on the carrier, and read back it would hold itself down.)
            in.sprint = keyHeld(VK_SHIFT) || (keys ? ctlSprint : (bind::down() & (bind::kA | bind::kL3)) != 0);
            in.viaGame = way == 3 && bind::blind();
            in.lx = keys ? kbTarget : lx, in.ly = keys ? (w ? 1.f : 0.f) - (s ? 1.f : 0.f) : ly;
            in.slide = cfg.slideOn && !menuBlocks && !wheel && front && bind::presses(bind::Slide) > 0;
            {
                static bool jumped = true;  // (the jump button as it goes down)
                const bool j = in.jump || (bind::down() & bind::kA) != 0;
                in.slideStop = j && !jumped, jumped = j;
                static double slidAt = -9;  // it ended the slide: it is no jump as well, until it is let go
                if (in.slideStop && slide::on()) slidAt = t;
                if (!j) slidAt = -9;
                if (slide::on() || slidAt > 0) in.jump = false;
            }
            in.slideIsBrake = bind::of(bind::Brake).keys.key == bind::of(bind::Slide).keys.key && bind::keysHeld(bind::Brake);
            {   // the key is the brake's as well: what may still be a tap brakes nothing
                static double slideAt = -9;
                if (in.slide && in.slideIsBrake && move::speed() * 3.6f >= cfg.slideMinKmh) slideAt = t;
                if (in.slideIsBrake && t - slideAt < 0.3) in.brakeHard = false;
            }
            in.wallJump = bind::held(bind::WallJump) || (bind::of(bind::WallJump).pad == bind::kA && (bind::down() & bind::kX));
            // The trigger (0.11.1): first of all the game's own attack control, whatever pad or mouse it comes from, read
            // although the slow motion keeps it from the game. Before, only a pad this mod or ViceHook could open was
            // seen: with the pad reaching GTA alone (HidHide on, the old connection still open), R2 was taken from the
            // game and fired nothing (user, 2026-12-21).
            float trigger = 0;
            const bool own = gamemem::control(hAttack, trigger), mouse = keyHeld(VK_LBUTTON);
            in.fire = std::max({own ? trigger : 0.f, mouse ? 1.f : 0.f, bind::rt()});
            in.fireSeen = own || way == 1 || way == 2 || mouse;
            if (g_boostOnR2) in.fire = mouse ? 1.f : 0.f, in.fireSeen = true;  // that pull is the boost, not a shot
in.wallBoost = keyHeld(VK_SHIFT) || bind::held(bind::Boost);
            float aim = 0;
            const bool aimSeen = gamemem::control(hAim, aim);
            in.aim = (aimSeen && aim >= 0.3f) || lt >= 0.3f || keyHeld(VK_RBUTTON);
            {   // (the menu open on a wall: he runs on as he did, or he would fall off it)
                static float wasX = 0, wasY = 0;
                if (menu::isOpen()) {
                    in = move::Input(), in.fireSeen = true;  // the menu is open: the figure is not controlled
                    if (wall::on()) in.lx = wasX, in.ly = wasY;
                } else wasX = in.lx, wasY = in.ly;
            }
            test::input(in);
            if (cfg.test && lab::pressed(hAttack)) in.fire = 1.f, in.fireSeen = true;
            if (cfg.test && lab::pressed(hAim)) in.aim = in.brakeHard = true;
            g_aiming = in.aim || (in.fire > 0.3f && !move::boost());
            g_standing = in.throttle < 0.05f && move::speed() < 0.5f && !move::riding();
            prof::lap(prof::pInput);
            if (camTurn() != 0.f) {
                static double looked = -10;
                float rx = 0, ry = 0;
                if ((bind::rightStick(rx, ry) && std::fabs(rx) + std::fabs(ry) > 0.2f) || (gameInFront() && GetTickCount64() - g_mouseMoveMs.load() < 120))
                    looked = t;
                cam::unwind(t - looked < 0.25);
            }
            if (attack::busy() && slide::weight() > 0 && slide::held() < 0) slide::drop("an attack");
            if (!prof::skip(prof::pMove) && !attack::busy()) move::tick(in, t, dt);
            if (!attack::busy()) move::shots(in, t, speedster::mode() != speedster::Off && !speedster::byClock());  // on his own clock his gun works as ever
            research::tick(me(), t, move::speed(), move::riding());
            prof::lap(prof::pMove);
            if (!prof::skip(prof::pCamera)) cam::tick(true, attack::busy() ? attack::speed() : move::speed(), dt);
            prof::lap(prof::pCamera);
        } else {
            // Dead, a fade, loading, another character: off the carrier at once; another camera alone may be a moment's blend.
            static double noControlT = 0, lastNo = 0;
            if (move::active()) {
                if (t - lastNo > 0.5) noControlT = t;
                lastNo = t;
                const Ped np = me();
                const bool dead = np.valid() && ENTITY::IS_ENTITY_DEAD(np);
                const bool away = CAM::IS_SCREEN_FADING_OUT() || CAM::IS_SCREEN_FADED_OUT() || DLC::GET_IS_LOADING_SCREEN_ACTIVE() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS();
                if (dead || away || t - noControlT > 0.6) attack::holding() ? void() : attack::stop(dead ? "dead" : away ? "a fade or loading" : "another camera");
                if (dead || away || t - noControlT > 0.6) move::letGo(dead ? "dead" : away ? "a fade or loading" : "another camera");
            }
            g_standing = false;
            cam::tick(false, 0.f, dt);  // eases the speed camera out
            g_kbSteer = 0.f;
            g_padSteer = 0.f;
            steer::reset();
        }

        attack::tick(t, dt, g_atkHeld);
        gait::tick(me(), t, dt, g_aiming);
        pose::tick(me(), t, move::worldScale());
        prof::lap(prof::pInput);
        if (!prof::skip(prof::pFx))
            fx::tick(t, g_chargeAt > 0 && cfg.chargeTime > 0.05f ? clampf(1.f - static_cast<float>(g_chargeAt - t) / cfg.chargeTime, 0.02f, 1.f) : 0.f);
        prof::lap(prof::pFx);
        rec::tick(t, dt);
        if (!prof::skip(prof::pDraw)) drawOverlay(t);
        prof::lap(prof::pDraw);
        prof::end();
        WAIT(0);
    }
}

}  // namespace

namespace sf {
void feedKey(int vk) {  // tests: a key goes down, by the way of the real one
    if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2) bind::onMouse(vk);
    else onKey(static_cast<DWORD>(vk), 1, 0, FALSE, FALSE, FALSE, FALSE);
}
}  // namespace sf

namespace sf::app {
void applyIni() {
    loadConfig();
    steer::loadMiddle();
    cam::resetOverride();
    fx::applyConfig();
}
void logGameState(const char* why) { logState(why); }
void toggleSpeedForce(bool atOnce) {
    if (atOnce) g_offAt = -1, move::comeDown(false), doToggle();
    else toggle();
}
void setLevel(int level) {
    move::setLevel(level);
    showLevel(move::level(), now());
}
}  // namespace sf::app

namespace {
// tests: the game's own crash report hides what really happened: every new kind of fault goes to SpeedForce\\faults.txt
int stackOf(uintptr_t rsp, uintptr_t base, char* out, int room) {
    int n = 0;
    __try {
        const auto* sp = reinterpret_cast<const uintptr_t*>(rsp);
        ULONG_PTR low = 0, high = 0;
        GetCurrentThreadStackLimits(&low, &high);
        for (int i = 0, k = 0; i < 400 && k < 28 && n < room - 12 && reinterpret_cast<uintptr_t>(sp + i + 1) <= high; i++)
            if (sp[i] > base && sp[i] < base + 0x6000000) n += sprintf_s(out + n, room - n, " %llx", sp[i] - base), k++;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}
LONG CALLBACK onFault(EXCEPTION_POINTERS* x) {
    const DWORD code = x->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_BREAKPOINT && code != EXCEPTION_PRIV_INSTRUCTION) return EXCEPTION_CONTINUE_SEARCH;
    static std::atomic<uintptr_t> seen[64];
    const uintptr_t rip = x->ContextRecord->Rip;
    if (rip - reinterpret_cast<uintptr_t>(getGameBase()) > 0x40000000 && !g_unloading) return EXCEPTION_CONTINUE_SEARCH;  // our own careful reads
    for (auto& s : seen) {
        uintptr_t was = s.load();
        if (was == rip) return EXCEPTION_CONTINUE_SEARCH;
        if (!was && s.compare_exchange_strong(was, rip)) {
            const uintptr_t base = reinterpret_cast<uintptr_t>(getGameBase());
            char b[1400];
            int n = sprintf_s(b, "%.3f fault %lx at %llx (game+%llx) %s %llx thread %lu\r\n  rax %llx rcx %llx rdx %llx rbx %llx rsi %llx rdi %llx r8 %llx r9 %llx r10 %llx r11 %llx rsp %llx\r\n  stack:", now(), code, rip, rip - base,
                              x->ExceptionRecord->NumberParameters > 1 && x->ExceptionRecord->ExceptionInformation[0] ? "write" : "read", x->ExceptionRecord->NumberParameters > 1 ? x->ExceptionRecord->ExceptionInformation[1] : 0ull, GetCurrentThreadId(),
                              x->ContextRecord->Rax, x->ContextRecord->Rcx, x->ContextRecord->Rdx, x->ContextRecord->Rbx, x->ContextRecord->Rsi, x->ContextRecord->Rdi, x->ContextRecord->R8, x->ContextRecord->R9, x->ContextRecord->R10, x->ContextRecord->R11, x->ContextRecord->Rsp);
            n += stackOf(x->ContextRecord->Rsp, base, b + n, static_cast<int>(sizeof b) - n - 4);
            n += sprintf_s(b + n, sizeof b - n, "\r\n");
            const HANDLE f = CreateFileW((dir() + L"SpeedForce\\faults.txt").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD w;
                WriteFile(f, b, static_cast<DWORD>(n), &w, nullptr);
                CloseHandle(f);
            }
            break;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
void unloadStep(const char* what, void (*step)()) {
    DWORD code = 0;
    void* at = nullptr;
    __try {
        step();
    } __except (code = GetExceptionInformation()->ExceptionRecord->ExceptionCode, at = GetExceptionInformation()->ExceptionRecord->ExceptionAddress, EXCEPTION_EXECUTE_HANDLER) {
        log("unload: the step \"%s\" faulted (%lx at %p; game at %p, the mod at %p), the others go on", what, code, at, getGameBase(), static_cast<void*>(g_module));
    }
}
void onUnload() {
    g_unloading = true;
    // a plugin reload (Insert): put the ped back as it was; a change into Flash stays (the reloaded plugin recalls it)
    // a step that faults must not keep the ones after it from running: the game's code would go on leading into this
    // plugin after it is gone
    unloadStep("phase", [] { phase::onUnload(); });
    unloadStep("gait", [] { gait::onUnload(); });
    unloadStep("attack", [] { attack::onUnload(); });
    unloadStep("fist", [] { fist::onUnload(); });
    unloadStep("pose", [] { pose::onUnload(); });
    unloadStep("clock", [] { speedster::onUnload(), pclock::onUnload(); });  // the world back to its own speed, his clock out
    unloadStep("menu", menu::onUnload);
    unloadStep("map", gamemem::restore);  // the minimap and the route the game's own again
    unloadStep("effects", fx::onUnload);
    unloadStep("sound", audio::onUnload);
    unloadStep("lab", lab::onUnload);
    unloadStep("tracer", tracer::onUnload);
    unloadStep("pad", hidpad::stop);
    unloadStep("warp", warp::onUnload);
    unloadStep("watch", hwwatch::onUnload);
    unloadStep("sounds", gamesound::onUnload);
    unloadStep("carrier", move::onUnload);
    unloadStep("figure", swap::dropPrepared);
    unloadStep("police", police::onUnload);
    unloadStep("knife", knife::onUnload);
    unloadStep("wanted", wanted::release);
    unloadStep("camera", cam::onUnload);
    unloadStep("mouse", stopMouseHook);
    log("unloaded (plugin reload)");
    if (g_veh) RemoveVectoredExceptionHandler(g_veh), g_veh = nullptr;
    logClose();  // (the next copy of the plugin wants to write it)
}
}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        setModule(module);
        scriptRegister(module, scriptMain);
        scriptRegister(module, police::backupMain);
        scriptRegister(module, knife::helperMain);
        keyboardHandlerRegister(onKey);
        unloadHandlerRegister(module, onUnload);
        starter::begin();
    } else if (reason == DLL_PROCESS_DETACH) {
        keyboardHandlerUnregister(onKey);
        stopMouseHook();
        scriptUnregister(module);
    }
    return TRUE;
}
