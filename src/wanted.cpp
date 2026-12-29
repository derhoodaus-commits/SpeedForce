// SpeedForce - the wanted level stays what it is through a change of the figure.
//
// The game keeps the stars with the ped, not with the player: a change with CHANGE_PLAYER_PED leaves them on the one who
// is left behind (user, 2026-12-23: six stars as Flash, none as Jason). So they are read before the change and given to
// the new one after it. How six stars are set is Kerosene's finding (MIT, player.cpp): the cap to 6 and the score's cap
// to 20000 first, as the game does itself; a raise only ever raises, so the old level is cleared before.
#include "wanted.h"

namespace sf::wanted {
namespace {
int g_want = -1;
double g_until = 0, g_next = 0;
int g_cap = -1;        // the game's cap, while the stars are held at none
double g_hold = 0;
}  // namespace
int level() {
    const Ped p = me();
    return p.valid() ? PLAYER::GET_PLAYER_WANTED_LEVEL(p) : 0;
}
void set(int stars) {
    const Ped p = me();
    if (!p.valid()) return;
    stars = std::max(0, std::min(6, stars));
    if (PLAYER::GET_PLAYER_WANTED_LEVEL(p) > stars) PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    if (stars == 6) PLAYER::SET_MAX_WANTED_LEVEL(6), PLAYER::_SET_MAX_WANTED_LEVEL_2(20000);
    if (stars > PLAYER::GET_PLAYER_WANTED_LEVEL(p)) PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(p, stars);
}
// The stars AND what the police have on him: the cap at none for a moment (Kerosene's finding, MIT). Without that they come
// back at the next crime, five of them for a single blow (measured).
void forget() {
    const Ped p = me();
    if (!p.valid()) return;
    if (g_cap < 0) g_cap = std::max(5, static_cast<int>(PLAYER::GET_MAX_WANTED_LEVEL()));
    PLAYER::SET_MAX_WANTED_LEVEL(0);
    PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, TRUE);
    PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    g_want = -1, g_hold = now() + 1.0;
}
void release() {
    if (g_cap < 0) return;
    PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(me(), FALSE);
    PLAYER::SET_MAX_WANTED_LEVEL(g_cap);
    g_cap = -1;
}
void keep(int stars) {
    if (!cfg.keepWanted) return;
    set(stars);
    g_want = stars, g_until = now() + 4.0, g_next = now() + 0.25;
    log("wanted: %d stars before the change, %d after it", stars, level());
}
void tick(double t) {
    if (g_cap >= 0) {
        if (t > g_hold) release();
        else PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me());
    }
    if (g_want < 0 || t < g_next) return;
    g_next = t + 0.25;
    const Ped p = me();
    if (t > g_until || !p.valid() || ENTITY::IS_ENTITY_DEAD(p)) {
        log("wanted: %d stars a moment later (%d before the change)", level(), g_want);
        g_want = -1;
        return;
    }
    // only missing ones are given back: what he earns in these seconds is his
    const int is = level();
    if (is < g_want) set(g_want), log("wanted: %d of %d stars: set again", is, g_want);
    else if (is > g_want) g_want = is;
}
}  // namespace sf::wanted
