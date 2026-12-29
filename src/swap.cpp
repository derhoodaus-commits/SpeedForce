// The character change, done the way VicePeds 1.0.4 (swap.cpp, MIT) and ViceMenu do it, because that is what works in
// build 1.0.2.1: SET_PLAYER_MODEL does nothing, so a ped of the model is spawned and the player moves into it with
// CHANGE_PLAYER_PED (_0x0AB768C90340657C, called as the game does: GET_PLAYER_INDEX(), ped, FALSE, TRUE, FALSE).
// The own character stays parked (hidden, not solid, frozen, unhurt) where the change happened.
//
// Getting along with the other swap tools:
//   - VicePeds keeps its change in CHARACTERSWAP_CHANGED_MODEL and refuses to change while VICEMENU_CHANGED_MODEL is
//     set. While we hold a change we set VICEMENU_CHANGED_MODEL (to a text ViceMenu itself can't parse, should it ever
//     be installed), so VicePeds' F3 menu won't swap the player away under us.
//   - Already Flash (through VicePeds' F3 menu or anything else): no change, only the speed mode.
//   - Someone else's change to another model: refused, so no tool loses the player's own character.
// Our own state outlives a plugin reload in SPEEDFORCE_CHANGED_MODEL, as VicePeds does with its own.
#include "movement.h"
#include "police.h"
#include "lang.h"
#include "swap.h"
#include "make.h"
#include "arms.h"
#include "wanted.h"
#include <cstdio>
#include <cwchar>

namespace sf::swap {
namespace {
constexpr uint64_t kChangePlayerPed = 0x0AB768C90340657Cull;
constexpr const wchar_t* kOurVar = L"SPEEDFORCE_CHANGED_MODEL";
constexpr const wchar_t* kParkingVar = L"SPEEDFORCE_PARKING";
constexpr const wchar_t* kVicePedsVar = L"CHARACTERSWAP_CHANGED_MODEL";
constexpr const wchar_t* kViceMenuVar = L"VICEMENU_CHANGED_MODEL";
constexpr const wchar_t* kOurMark = L"SpeedForce";

Ped g_own, g_flash, g_ready;
double g_readyAt;
uint64_t g_ownKey, g_flashKey;
bool g_holding;
bool g_testNoHold = false;
bool g_testStay = false;  // tests: the own character stays where it is
uint32_t g_heldSeen = 0;

bool envSet(const wchar_t* name, std::wstring* value = nullptr) {
    wchar_t v[160];
    const DWORD n = GetEnvironmentVariableW(name, v, 160);
    if (n == 0 || n >= 160) return false;
    if (value) *value = v;
    return true;
}
bool still(Ped p, uint64_t key) { return p.valid() && ENTITY::DOES_ENTITY_EXIST(p) && modelOf(p) == key; }

void remember() {
    if (g_own.valid()) {
        wchar_t v[160];
        swprintf(v, 160, L"%llx %llx %llx %llx %llx %llx", static_cast<unsigned long long>(g_own.a),
                 static_cast<unsigned long long>(g_own.b), static_cast<unsigned long long>(g_flash.a),
                 static_cast<unsigned long long>(g_flash.b), static_cast<unsigned long long>(g_ownKey),
                 static_cast<unsigned long long>(g_flashKey));
        SetEnvironmentVariableW(kOurVar, v);
        SetEnvironmentVariableW(kViceMenuVar, kOurMark);
    } else {
        SetEnvironmentVariableW(kOurVar, nullptr);
        std::wstring vm;
        if (envSet(kViceMenuVar, &vm) && vm == kOurMark) SetEnvironmentVariableW(kViceMenuVar, nullptr);
    }
}
void markParking(Ped p) {
    wchar_t v[80];
    swprintf(v, 80, L"%llx %llx", static_cast<unsigned long long>(p.a), static_cast<unsigned long long>(p.b));
    SetEnvironmentVariableW(kParkingVar, p.valid() ? v : nullptr);
}
void clearState() {
    g_own = g_flash = Ped{};
    g_ownKey = g_flashKey = 0;
}
void park(Ped p, bool on) {
    ENTITY::SET_ENTITY_VISIBLE(p, !on);
    ENTITY::SET_ENTITY_COLLISION(p, !on, !on, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(p, on);
    ENTITY::SET_ENTITY_INVINCIBLE(p, on);
}
void deletePed(Ped p) {
    if (p.valid() && ENTITY::DOES_ENTITY_EXIST(p)) ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&p));
}
bool switchTo(Ped p) {
    const BOOL said = vh::invoke<BOOL>(kChangePlayerPed, PLAYER::GET_PLAYER_INDEX(), p, FALSE, TRUE, FALSE);
    for (int i = 0; i < 10 && !same(me(), p); i++) WAIT(0);
    if (!same(me(), p)) {
        log("swap: CHANGE_PLAYER_PED returned %d and the player ped did not change", said);
        return false;
    }
    return true;
}
void releaseSaves() {
    if (g_holding) holdGameSaves(0);
    g_holding = false;
    g_heldSeen = 0;
}
}  // namespace

const char* refusal();
bool available() { return nativeExists(kChangePlayerPed) != FALSE; }

bool prepared() { return g_ready.valid() && ENTITY::DOES_ENTITY_EXIST(g_ready); }
void keepPrepared() {
    if (!prepared()) return;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_ready, vec(at.x, at.y, at.z - 30.f), FALSE, FALSE, FALSE, 0.f);
}
void dropPrepared() {
    if (prepared()) deletePed(g_ready);
    g_ready = Ped{};
}
void prepare() {
    if (prepared() || g_own.valid() || !available() || refusal() || isFlash()) return;
    if (envSet(kViceMenuVar) || envSet(kVicePedsVar)) return;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    Ped e{};
    if (!make::ped(cfg.flashModel, vec(at.x, at.y, at.z - 30.f), 0.f, &e)) return;
    park(e, true);
    g_ready = e;
    g_readyAt = now();
    log("swap: Flash made ahead of the change");
}

void recall() {
    std::wstring v;
    unsigned long long n[6];
    if (envSet(kOurVar, &v) && swscanf_s(v.c_str(), L"%llx %llx %llx %llx %llx %llx", &n[0], &n[1], &n[2], &n[3], &n[4], &n[5]) == 6) {
        g_own = Ped{n[0], n[1]};
        g_flash = Ped{n[2], n[3]};
        g_ownKey = n[4];
        g_flashKey = n[5];
        log("swap: recalled our change after a reload (own model %016llx)", n[4]);
    }
    if (envSet(kParkingVar, &v) && swscanf_s(v.c_str(), L"%llx %llx", &n[0], &n[1]) == 2) {
        const Ped parked{n[0], n[1]};
        if (same(me(), parked)) park(parked, false);  // a reload in the middle of a change left it parked
        markParking(Ped{});
    }
}

// For tests: one of the parked own character's states at a time, to find which of them a game script minds.
void testPark(const char* what, bool on) {
    if (!still(g_own, g_ownKey)) return log("test park: no parked character");
    const std::string w = what;
    if (w == "vis") ENTITY::SET_ENTITY_VISIBLE(g_own, on);
    else if (w == "coll") ENTITY::SET_ENTITY_COLLISION(g_own, on, on, FALSE);
    else if (w == "freeze") ENTITY::FREEZE_ENTITY_POSITION(g_own, on);
    else if (w == "inv") ENTITY::SET_ENTITY_INVINCIBLE(g_own, on);
    else if (w == "near") {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_own, vec(at.x + 2.f, at.y, at.z), FALSE, FALSE, FALSE, 0.f);
    } else if (w == "stay") {
        g_testStay = on;
    } else if (w == "hold") {
        g_testNoHold = !on;
        if (!on) holdGameSaves(0);
    } else return log("test park: unknown '%s'", what);
    const Vector3 o = ENTITY::GET_ENTITY_COORDS(g_own, FALSE), m = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    log("test park: %s %d; the own character is %.0f m away, visible %d", what, on, std::sqrt((o.x - m.x) * (o.x - m.x) + (o.y - m.y) * (o.y - m.y) + (o.z - m.z) * (o.z - m.z)),
        ENTITY::IS_ENTITY_VISIBLE(g_own));
}

// For tests: another own character. The one before stays where he was, unseen; a passer-by made for this is deleted again.
void testBecome(const char* who) {
    if (g_own.valid() || isFlash()) return log("become: off first");
    static Ped made{};
    const Ped was = me();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(was, FALSE);
    const std::string w = who;
    Ped next{};
    if (w == "lucia" || w == "jason") {
        const Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(w == "lucia" ? 0xD058819Fu : 0x072B3FF4u);
        const auto ped = [&] { const Entity e = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc); return Ped{e.a, e.b}; };
        next = pc.valid() ? ped() : Ped{};
        if (pc.valid() && !(next.valid() && ENTITY::DOES_ENTITY_EXIST(next))) {
            PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
            for (int i = 0; i < 200; i++) {
                next = ped();
                if (next.valid() && ENTITY::DOES_ENTITY_EXIST(next)) break;
                WAIT(0);
            }
        }
    } else make::ped(police::keyOf(who), vec(at.x, at.y, at.z), 0.f, &next);
    if (!next.valid() || !ENTITY::DOES_ENTITY_EXIST(next)) return log("become: %s is not to be had", who);
    dropPrepared();
    park(was, true);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(next, vec(at.x, at.y, at.z), FALSE, FALSE, FALSE, 0.f);
    park(next, false);
    if (!switchTo(next)) return park(was, false), log("become: the player did not change");
    if (same(was, made)) deletePed(made), made = Ped{};
    if (w != "lucia" && w != "jason") made = next;
    log("become: %s (model %016llx)", who, static_cast<unsigned long long>(modelOf(me())));
}

// Renews the hold on the game's saves while the player is our Flash ped. Called every tick, by the self-test's empty
// ticks too: a hold that lapses lets the game save as Flash.
void keepHold() {
    if (!g_own.valid() || g_testNoHold) return;
    const uint32_t held = holdGameSaves(1500);
    g_holding = true;
    if (held != g_heldSeen) {
        log("saves: the game asked for a save while the player is Flash (waiting: %s%s%s): it is made once the player is Jason again",
            held & 4 ? "autosave " : "", held & 3 ? "story save " : "", held ? "" : "none");
        g_heldSeen = held;
    }
}
uint32_t heldSaves() { return g_heldSeen; }

bool isFlash() {
    const Ped p = me();
    return p.valid() && modelOf(p) == cfg.flashModel;
}
Ped own() { return g_own; }
bool isOwn(const Entity& e) { return g_own.valid() && same(e, g_own); }
bool changedByUs() { return g_own.valid() && same(me(), g_flash); }

const char* refusal() {
    const Ped p = me();
    if (!p.valid()) return TRA("msg.wait_control", "wait until you are in control");
    if (ENTITY::IS_ENTITY_DEAD(p)) return TRA("msg.not_down", "not while you are down");
    if (PED::GET_VEHICLE_PED_IS_USING(p, FALSE).valid() || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE))
        return TRA("msg.not_in_vehicle", "not in a vehicle");
    return nullptr;
}

bool toFlash() {
    if (!available()) return notify("%s", TRA("msg.no_change", "this build of the game cannot change the character")), false;
    if (const char* r = refusal()) return notify("%s", r), false;
    std::wstring vm;
    if (envSet(kViceMenuVar, &vm) && vm != kOurMark)
        return notify("%s", TRA("msg.other_tool", "another tool changed your character: go back to your own there first")), false;
    if (envSet(kVicePedsVar)) return notify("%s", TRA("msg.vicepeds", "VicePeds changed your character: go back to your own in its F3 menu first")), false;
    const int stars = wanted::level();
    speedster::oneClock();  // (with two clocks nobody would ever see the new figure: the police aimed and never fired, 1.1.0)
    const Ped cur = me();
    const uint64_t curKey = modelOf(cur);
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(cur, FALSE);
    const float heading = ENTITY::GET_ENTITY_HEADING(cur);
    arms::note();
    markParking(cur);
    park(cur, true);
    Ped e{};
    const bool ahead = prepared();
    if (ahead) {
        e = g_ready;
        g_ready = Ped{};
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, at, FALSE, FALSE, FALSE, 0.f);
        ENTITY::SET_ENTITY_HEADING(e, heading);
        park(e, false);
    } else if (!make::ped(cfg.flashModel, at, heading, &e)) {
        park(cur, false);
        markParking(Ped{});
        log("swap: spawnPed refused model %016llx (ViceHook.log says why)", static_cast<unsigned long long>(cfg.flashModel));
        return notify("%s", TRA("msg.no_spawn", "the game did not create the Flash character (see ViceHook.log)")), false;
    }
    ENTITY::SET_ENTITY_VISIBLE(e, TRUE);
    if (!switchTo(e)) {
        deletePed(e);
        park(cur, false);
        markParking(Ped{});
        return notify("%s", TRA("msg.refused", "the game refused the change into Flash")), false;
    }
    ENTITY::SET_ENTITY_VISIBLE(e, TRUE);
    // Flash came out of spawnPed about 0.8 m above the ground and dropped for a second (user's test, 2026-12-20): put
    // his hips exactly where Jason's were, standing on the same ground.
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, at, FALSE, FALSE, FALSE, 0.f);
    ENTITY::SET_ENTITY_HEADING(e, heading);
    g_own = cur;
    g_ownKey = curKey;
    g_flash = e;
    g_flashKey = cfg.flashModel;
    remember();
    markParking(Ped{});
    wanted::keep(stars);
    arms::give(e);
    log("swap: now Flash (asked %016llx, the game says %016llx); own %016llx parked", static_cast<unsigned long long>(cfg.flashModel),
        static_cast<unsigned long long>(modelOf(me())), static_cast<unsigned long long>(curKey));
    return true;
}

bool backToOwn() {
    if (!g_own.valid()) return false;
    if (const char* r = refusal()) return notify("%s", r), false;
    const Ped own = g_own, cur = me();
    if (!same(cur, g_flash)) return watch(), false;
    if (!still(own, g_ownKey)) {
        clearState();
        remember();
        releaseSaves();
        return notify("%s", TRA("msg.own_gone", "your own character is gone: please load a saved game")), false;
    }
    const int stars = wanted::level();
    speedster::oneClock();
    ENTITY::SET_ENTITY_COORDS(own, ENTITY::GET_ENTITY_COORDS(cur, FALSE), FALSE, FALSE, FALSE, FALSE, -1.0f);
    ENTITY::SET_ENTITY_HEADING(own, ENTITY::GET_ENTITY_HEADING(cur));
    markParking(cur);
    park(cur, true);
    park(own, false);
    if (!switchTo(own)) {
        park(own, true);
        park(cur, false);
        markParking(Ped{});
        return notify("%s", TRA("msg.refused_back", "the game refused the change back")), false;
    }
    deletePed(cur);
    clearState();
    remember();
    markParking(Ped{});
    releaseSaves();
    wanted::keep(stars);
    log("swap: back to the own character");
    return true;
}

bool watch() {
    if (!g_own.valid()) return releaseSaves(), false;
    const Ped p = me();
    if (!p.valid()) return false;  // a load or a transition: wait
    if (!same(p, g_flash)) {
        // The game gave the player another ped (mission, death, a load): nothing of ours to undo but the parked
        // character and the Flash ped we made.
        log("swap: the game switched the player away from our Flash ped; own character %s",
            still(g_own, g_ownKey) ? "unparked" : "gone");
        if (still(g_own, g_ownKey)) park(g_own, false);
        if (still(g_flash, g_flashKey)) deletePed(g_flash);
        clearState();
        remember();
        releaseSaves();
        return true;
    }
    // A save while the player is a model can load the wrong lead (ViceHook docs/research/player-model.md): hold the
    // game's own saves until the player is Jason again. ViceHook makes a held save once the hold ends.
    // The parked own character goes along, out of sight under Flash. Left where the change was made, it makes the
    // game script that ViceHook runs the plugins in call on about 15 frames a second only, once Flash is some way off
    // (measured 2026-12-20: ticks on 30 % of the frames; next to Flash again, on all of them within 4 s).
    if (cfg.ownFollows && !g_testStay && still(g_own, g_ownKey)) {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_own, vec(at.x, at.y, at.z - cfg.ownBelow), FALSE, FALSE, FALSE, 0.f);
    }
    if (g_testNoHold) return false;
    keepHold();
    return false;
}
}  // namespace sf::swap
