// SpeedForce - Flash carries what the own character carries.
//
// The Flash ped comes from the game with bare hands: whoever pulled a gun as Jason had none as Flash, and the weapon
// button did nothing (user, 2026-12-23: "sometimes I can't draw the gun"). So what the own character has on him is given to
// the new one: noted before the change, then given one by one, a few frames each, while he stands or runs, the one he
// held first, and that one is in his hand again after all of them: the game puts every gun it gives into his hand, so he
// stood there with the last one given (Jason held the pistol, Flash the shotgun). Only these; nothing is taken from Jason, and his own inventory stays as it is.
#include "arms.h"
#include "make.h"

#include <vector>

namespace sf::arms {
namespace {
constexpr uint32_t kAll[] = {
#include "arms_list.inc"
};
constexpr uint32_t kUnarmed = 0x5595784Fu;
struct Arm { uint32_t w = 0, ammoType = 0; int ammo = 0; };
std::vector<Arm> g_list;
uint32_t g_held = 0;
Ped g_to{};
size_t g_at = 0;
bool g_on = false;
int g_got = 0, g_tries = 0;
double g_t0 = 0, g_next = 0;

uint32_t held(const Ped& p) {
    alignas(16) uint64_t out[2] = {};
    vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, out, 0, FALSE);  // GET_CURRENT_PED_WEAPON
    return static_cast<uint32_t>(out[0]);
}
void inHand(const Ped& p, uint32_t w) { WEAPON::SET_CURRENT_PED_WEAPON(p, w ? w : kUnarmed, TRUE, 0, FALSE, FALSE, 0); }
}  // namespace
bool busy() { return g_on; }
void note() {
    g_list.clear();
    g_on = false;
    const Ped p = me();
    if (!cfg.keepWeapons || !p.valid()) return;
    g_held = held(p);
    for (const uint32_t w : kAll) {
        if (w == 0xCCCA787Du) continue;  // the fishing rod: the other figure has no place for it, and one was left on the ground with every change
        if (w == kUnarmed || !WEAPON::IS_PED_CARRYING_WEAPON(p, w)) continue;
        Arm a;
        a.w = w;
        a.ammoType = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(p, w);
        a.ammo = a.ammoType ? WEAPON::GET_PED_AMMO_BY_TYPE(p, a.ammoType) : 0;
        if (w == g_held) g_list.insert(g_list.begin(), a);
        else g_list.push_back(a);
        if (cfg.test) log("arms: he carries %08x, %d rounds", a.w, a.ammo);
    }
}
void give(const Ped& to) {
    if (!cfg.keepWeapons || g_list.empty()) return;
    g_to = to, g_at = 0, g_got = 0, g_tries = 0, g_on = true, g_t0 = now(), g_next = g_t0 + 0.05;
}
void tick(double t) {
    if (!g_on || t < g_next) return;
    if (!same(me(), g_to) || ENTITY::IS_ENTITY_DEAD(g_to)) {
        g_on = false;
        return;
    }
    if (g_at >= g_list.size()) {  // all there: the one the own character held is in his hand, looked at until it is
        const uint32_t h = held(g_to), want = g_held ? g_held : kUnarmed;
        if (h != want && g_tries++ < 12) {
            inHand(g_to, want);
            g_next = t + 0.12;
            return;
        }
        g_on = false;
        log("arms: he carries %d of %d weapons of the own character, %.1f s after the change; in his hand %08x (the own character: %08x)", g_got,
            static_cast<int>(g_list.size()), t - g_t0, h, want);
        return;
    }
    const Arm& a = g_list[g_at++];
    const bool ok = WEAPON::IS_PED_CARRYING_WEAPON(g_to, a.w) || make::weapon(g_to, a.w);
    if (ok) {
        g_got++;
        if (a.ammoType && a.ammo > 0) WEAPON::SET_PED_AMMO_BY_TYPE(g_to, a.ammoType, a.ammo, 0);
        inHand(g_to, g_held);
    } else log("arms: the game did not give him %08x", a.w);
    g_next = now() + 0.1;
}
}  // namespace sf::arms
