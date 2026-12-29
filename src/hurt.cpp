// SpeedForce - what a bullet does to him (1.1.0).
//
// "Six stars and they leave me alone" (user, 2026-12-26), measured: they did shoot, 555 shots in 45 seconds and 364 of them into him. He saw nothing of it,
// for with the God Mode and the No Ragdoll of another mod the game leaves out everything a hit does: no health lost, no start, no red edge, no sound.
// The bullets are still counted, though. So the mod shows them itself: he is jerked back where he is hit, the edge of the screen goes red on the side they
// come from, it cracks, the pad shakes. And once a session it says why it does not hurt.
//   [player] god_mode: nothing hurts him (1.3.0); then "in earnest" below means nothing
//   [police] hits: 0 as the game has it, 1 felt, 2 they hurt him in earnest, whatever another mod says about God Mode
#include "hurt.h"
#include "attack.h"
#include "audio.h"
#include "lang.h"
#include "movement.h"
#include "police.h"
#include "pose.h"
#include "slide.h"
#include "swap.h"
#include "wall.h"
#include "wanted.h"

#include <cmath>
#include <cstdlib>

namespace sf::hurt {
namespace {
float g_red = 0;
Vector3 g_from{};
double g_fromT = -100, g_was = 0, g_nextFeel = 0, g_nextSound = 0;
int g_count = -1, g_health = -1, g_all = 0;
bool g_told = false, g_opened = false;
double g_hitT = -100;  // the last bullet that hit him
float rnd() { return (std::rand() % 1000) / 1000.f; }

void feel(const Ped& p, double t, int n) {
    if (cfg.policeRedEdge) g_red = std::min(1.f, g_red + 0.34f + 0.08f * n);
    if (t >= g_nextSound) g_nextSound = t + 0.055, audio::bullet(0.75f + 0.25f * rnd());
    if (t < g_nextFeel) return;
    g_nextFeel = t + 0.09;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE), ahead = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
    float x = 0, y = 1;  // the way to the shooter in his own space: right, ahead
    if (t - g_fromT < 1.5) {
        const float dx = g_from.x - at.x, dy = g_from.y - at.y, d = std::max(0.1f, std::sqrt(dx * dx + dy * dy));
        y = (dx * ahead.x + dy * ahead.y) / d, x = (dx * ahead.y - dy * ahead.x) / d;
    }
    // hit from ahead the chest goes back, and one shoulder more than the other
    const float k = 0.75f + 0.5f * rnd(), side = rnd() < 0.5f ? -1.f : 1.f;
    if (cfg.policeJerk && !attack::busy() && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) pose::jolt(side * 17.f * k, -15.f * y * k, -14.f * x * k);
    if (cfg.fxShake) CAM::SHAKE_GAMEPLAY_CAM(static_cast<int>(joaat("JOLT_SHAKE")), 0.10f + 0.05f * rnd());
    PAD::SET_CONTROL_SHAKE(0, 90, 170);
}
}  // namespace

void shotFrom(const Vector3& at) { g_from = at, g_fromT = now(); }
float amount(float dir[3]) {
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    const bool know = now() - g_fromT < 2.5;
    dir[0] = know ? g_from.x - at.x : 0, dir[1] = know ? g_from.y - at.y : 0, dir[2] = 0;
    const float d = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1]);
    if (d > 0.1f) dir[0] /= d, dir[1] /= d;
    return cfg.policeRedEdge ? g_red : 0.f;
}
int count() { return g_all; }
void test(float n) {
    const Ped p = me();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE), a = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
    shotFrom(vec(at.x + 20 * a.x, at.y + 20 * a.y, at.z));
    g_nextFeel = 0, feel(p, now(), static_cast<int>(n));
}
void tick(double t) {
    const float dt = static_cast<float>(std::min(0.1, std::max(0.0, t - g_was)));
    g_was = t;
    g_red = std::max(0.f, g_red - dt * (0.55f + 1.1f * g_red));
    const Ped p = me();
    const bool on = cfg.policeHits > 0 && (swap::isFlash() || move::active() || police::after(wanted::level())) && p.valid() && !ENTITY::IS_ENTITY_DEAD(p);
    const bool earnest = on && cfg.policeHits == 2 && wanted::level() > 0 && !cfg.godMode;
    if (earnest) {
        if (!ENTITY::GET_ENTITY_CAN_BE_DAMAGED(p)) g_opened = true;
        ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE), ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE);
    } else if (g_opened) g_opened = false, ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);  // (as the other mod had it)
    if (!on) return void((g_count = -1, g_health = -1));
    const int n = MISC::_GET_NUMBER_OF_BULLETS_IMPACTED_ENTITY(p, FALSE, FALSE), h = ENTITY::GET_ENTITY_HEALTH(p);
    int hits = g_count >= 0 && n > g_count ? n - g_count : 0;
    const bool lost = g_health >= 0 && h < g_health;
    if (!hits && lost && t - g_fromT < 0.35) hits = 1;
    g_count = n, g_health = h;
    if (!hits) return;
    g_all += hits, g_hitT = t;
    static int free_ = 0;  // one after the other without losing anything (a vest takes a few, not so many)
    free_ = lost ? 0 : free_ + hits;
    feel(p, t, std::min(hits, 5));
    if (!g_told && !cfg.godMode && free_ >= 15 && cfg.policeHits == 1 && wanted::level() > 0) {
        g_told = true;
        log("hurt: %d bullets have hit him and he lost nothing: another mod's God Mode is on", g_all);
        notify("%s", TRA("msg.godmode", "The police hit you, but God Mode of another mod is on: no damage. (Menu: Police: their hits)"));
    }
}
// "Turn ragdoll off again" ... "No, he falls over" (user, 2026-12-27), with Kerosene's No Ragdoll on. The speed mode held him up only in its own tick: not
// during an attack, not after it went off, not across a reload. So here, in every tick, whoever leads him; and whatever throws him down all the same
// is undone at once and written down with its cause.
// And a third thing that looks like falling: at a bullet with somebody behind it the game doubles him over and spins him round for a second (his chest
// goes 0.73 m aside), no ragdoll and no task. This switch of the game's own (found by going through all 1,116 of them, 2026-12-27) leaves 0.08 m of it;
// he is hit and hurt as before. 932 does the same; 0 for everybody by itself.
constexpr int kNoReeling = 689;
Ped g_steady;
void steady(const Ped& p, bool on) {
    if (g_steady.valid() && (!on || !same(g_steady, p))) {
        if (ENTITY::DOES_ENTITY_EXIST(g_steady)) PED::SET_PED_CONFIG_FLAG(g_steady, kNoReeling, FALSE);
        g_steady = Ped{};
    }
    if (!on || (same(g_steady, p) && PED::GET_PED_CONFIG_FLAG(p, kNoReeling))) return;
    PED::SET_PED_CONFIG_FLAG(p, kNoReeling, TRUE), g_steady = p;
}
void stand(double t, bool control) {
    static Ped held;
    static double lowT = 0, clearT = -10, saidT = -10;
    static int falls = 0;
    const Ped p = me();
    const bool there = p.valid() && ENTITY::DOES_ENTITY_EXIST(p);
    const bool on = cfg.noRagdoll && there && (swap::isFlash() || move::active());
    steady(p, on);
    if (held.valid() && (!on || !same(held, p))) {
        if (ENTITY::DOES_ENTITY_EXIST(held)) move::stayUp(held, false);
        held = Ped{};
    }
    if (!on || ENTITY::IS_ENTITY_DEAD(p)) return void(lowT = 0);
    move::stayUp(p, true), held = p;
    if (!control || PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) || PED::IS_PED_SWIMMING(p) || ENTITY::IS_ENTITY_IN_WATER(p)) return void(lowT = 0);
    const bool limp = PED::IS_PED_RAGDOLL(p) != FALSE, up = TASK::IS_PED_GETTING_UP(p) != FALSE;
    // down by a movement of the game's, not limp: his head lower than his middle
    const int head = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat("SKEL_Head")));
    const float high = head < 0 ? 1.f : ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, head).z - ENTITY::GET_ENTITY_COORDS(p, FALSE).z;
    const bool own = attack::busy() || slide::weight() > 0 || wall::on() || PED::IS_PED_CLIMBING(p) || PED::IS_PED_VAULTING(p) || PED::_IS_PED_CLIMBING_LADDER(p);
    if (cfg.test && head >= 0) {  // tests: how often a hit makes him reel (his head goes sideways from over his feet, or down)
        static double from = 0, reelT = -1;
        static int reels = 0, hits0 = 0;
        static float worst = 0;
        const Vector3 h = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, head), at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        const float off = std::hypot(h.x - at.x, h.y - at.y) + std::max(0.f, 0.5f - high);
        worst = std::max(worst, off);
        if (off > 0.30f && t - reelT > 0.8) reels++;
        if (off > 0.30f) reelT = t;
        if (t - from > 10) {
            if (g_all > hits0) log("stand: 10 s, %d hits, he reeled %d times, his head %.2f m off at most, proofs %d", g_all - hits0, reels, worst, static_cast<int>(ENTITY::GET_ENTITY_PROOFS(p)));
            from = t, reels = 0, worst = 0, hits0 = g_all;
        }
    }
    if (own || high > -0.15f) lowT = 0;
    else if (lowT == 0) lowT = t;
    const bool low = lowT > 0 && t - lowT > 0.12, shot = t - g_hitT < 1.0;
    // This game has a fall that is no ragdoll at all, and no blocking keeps him from it: IS_PED_RAGDOLL says no, and he sinks down and lies there, by these
    // tasks (seen 2026-12-27; standing, walking and under fire he has none of them). So he is up again with the first of them, before he is down.
    const bool struck = !attack::busy() && (TASK::GET_IS_TASK_ACTIVE(p, 7) || TASK::GET_IS_TASK_ACTIVE(p, 319) || TASK::GET_IS_TASK_ACTIVE(p, 439));
    if (!limp && !up && !low && !struck) return;
    const bool raise = limp || up || struck ? t - clearT > 0.25 : shot && t - clearT > 3.0;  // (lying down of his own accord he may)
    if (t - saidT > 1.0) {
        char tasks[200] = "";
        size_t n = 0;
        for (int i = 0; i < 640 && n < sizeof tasks - 8; i++)
            if (TASK::GET_IS_TASK_ACTIVE(p, i)) n += static_cast<size_t>(std::snprintf(tasks + n, sizeof tasks - n, " %d", i));
        log("stand: he is down (%d): limp %d, getting up %d, struck %d, by a movement %d (head %.2f m), last bullet %.1f s ago, %d stars, can be hurt %d, speed mode %d, attack %d, %.0f km/h, tasks%s: %s", ++falls,
            limp, up, struck, low, high, std::min(99.0, t - g_hitT), wanted::level(), ENTITY::GET_ENTITY_CAN_BE_DAMAGED(p) != FALSE, move::active(), attack::busy(),
            ENTITY::GET_ENTITY_SPEED(p) * 3.6f, tasks, raise ? "stood up again" : "left alone");
        saidT = t;
    }
    if (raise) TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE), clearT = t, lowT = 0;
}
// [player] god_mode. Whoever the player is: the figure he was before can be hurt again, except his own character parked under Flash, who is out of the
// world's reach anyway (swap.cpp gives him back as he was). Said again twice a second and as soon as something of the game's has taken it away.
Ped g_god;
void letGo() {
    if (g_god.valid() && ENTITY::DOES_ENTITY_EXIST(g_god) && !swap::isOwn(g_god)) ENTITY::SET_ENTITY_INVINCIBLE(g_god, FALSE), ENTITY::SET_ENTITY_CAN_BE_DAMAGED(g_god, TRUE);
    g_god = Ped{};
}
void god(double t) {
    static double next = 0;
    const Ped p = me();
    const bool there = p.valid() && ENTITY::DOES_ENTITY_EXIST(p);
    if (g_god.valid() && (!cfg.godMode || (there && !same(g_god, p)))) {
        letGo();
        if (!cfg.godMode) log("god mode: off");
    }
    if (!cfg.godMode || !there || ENTITY::IS_ENTITY_DEAD(p)) return;
    if (same(g_god, p) && t < next && !ENTITY::GET_ENTITY_CAN_BE_DAMAGED(p)) return;
    if (!same(g_god, p)) log("god mode: on (%s)", swap::isFlash() ? "Flash" : "his own character");
    ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE), ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE);
    g_god = p, next = t + 0.5;
}
void onUnload() {
    steady(Ped{}, false);
    letGo();
    if (g_opened && me().valid()) ENTITY::SET_ENTITY_INVINCIBLE(me(), TRUE);
}
}  // namespace sf::hurt
