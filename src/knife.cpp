// SpeedForce - the hunting knife of the knife attack.
//
// The game's own Hunting Knife as a plain object, not as a weapon: his weapons, his ammunition and what the game thinks he
// holds stay as they are. It is made as soon as he is Flash, waits unseen on his hand, and is only shown for the attack.
#include "knife.h"
#include "make.h"
#include "movement.h"
#include "police.h"
#include "swap.h"

namespace sf::knife {
namespace {
constexpr uint32_t kWeapon = 0x6B992EEEu;  // the Hunting Knife
constexpr const char* kHelper = "s_m_x_vc_policedispatch_00";
constexpr uint64_t g_key = 0xa5cc794af8aaf42eull;  // the Hunting Knife's model (read off the weapon 6B992EEE in his hand)
Object g_obj{};
Ped g_on{};
bool g_shown = false, g_failed = false, g_ask = false;
double g_next = 0;
Vector3 g_off{0.08f, 0.035f, -0.03f}, g_rot{-90, 90, 0};  // against the hand bone: the blade out of the top of the fist, edge down (degrees)
int bone() {  // (IK_R_Hand is where the game's own knives are, but it does not hang on the arm: our poses leave it behind. PH_R_Hand is turned about by the game now and then)
    const int k = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(me(), static_cast<int>(joaat("SKEL_R_Hand")));
    return k >= 0 ? k : ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(me(), static_cast<int>(joaat("SKEL_R_Hand")));
}
bool there() { return g_obj.valid() && ENTITY::DOES_ENTITY_EXIST(g_obj); }
void attach() {
    ENTITY::SET_ENTITY_COLLISION(g_obj, FALSE, FALSE, FALSE);
    ENTITY::ATTACH_ENTITY_TO_ENTITY(g_obj, me(), bone(), g_off, vec(g_rot.x * kDeg, g_rot.y * kDeg, g_rot.z * kDeg), FALSE, FALSE, FALSE, FALSE, 2);
    g_on = me();
}
bool wanted() { return cfg.atkOn && cfg.knifeOn && move::active() && me().valid() && !ENTITY::IS_ENTITY_DEAD(me()); }
}  // namespace
void helperMain() {
    for (;;) {
        scriptWait(250);
        if (!wanted() || there() || g_failed) continue;
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        // As a plain object of that model it is black: only a weapon gets its paint from the game. So somebody unseen is handed
        // one, far below the ground, has it taken away again and is gone.
        const Vector3 far_ = vec(at.x, at.y, at.z - 40.f);
        Object o{};
        Ped helper{};
        if (make::ped(police::keyOf(kHelper), far_, 0.f, &helper) && helper.valid()) {
            // (he stays visible: what he holds would be unseen for good otherwise)
            ENTITY::SET_ENTITY_COLLISION(helper, FALSE, FALSE, FALSE);
            ENTITY::FREEZE_ENTITY_POSITION(helper, TRUE);
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(helper, TRUE);
            if (make::weapon(helper, kWeapon)) {
                WEAPON::SET_CURRENT_PED_WEAPON(helper, kWeapon, TRUE, 0, FALSE, FALSE, 0);
                for (int i = 0; i < 12 && !o.valid(); i++) {
                    scriptWait(100);
                    const Entity w = WEAPON::GET_WEAPON_OBJECT_FROM_PED(helper);
                    if (w.valid() && ENTITY::DOES_ENTITY_EXIST(w)) o = Object(w);
                }
            }
            alignas(16) Entity cell = helper;
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&cell));
        }
        if (o.valid() && ENTITY::DOES_ENTITY_EXIST(o)) {
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(o, TRUE, TRUE);
            if (cfg.test) log("knife: a real one, model %016llx", static_cast<unsigned long long>(modelOf(o)));
        } else if (o = Object{}; !make::object(g_key, vec(at.x, at.y, at.z - 30.f), &o) || !o.valid()) {
            static int tries = 0;
            if (++tries > 4) g_failed = true, log("knife: the game makes no knife here");
            continue;
        } else {
            log("knife: only the plain model");
        }
        ENTITY::SET_ENTITY_VISIBLE(o, FALSE);
        g_obj = o, g_shown = false;
        attach();
        static bool told = false;
        if (!told) told = true, log("knife: ready");
    }
}
void tick(double t) {
    if (!there()) return void(g_shown = false);
    if (g_ask != g_shown) show(g_ask);  // (it was not made yet when it was asked for)
    if (t > g_next) {
        g_next = t + 0.5;
        if (!wanted()) return onUnload();
        if (!same(g_on, me())) attach();
    }
}
void show(bool on) {
    g_ask = on;
    if (on == g_shown || !there()) return;
    if (on) attach();
    g_shown = on;
    ENTITY::SET_ENTITY_VISIBLE(g_obj, on);
}
bool shown() { return g_shown; }
bool ready() { return there(); }
bool blade(Vector3& hilt, Vector3& tip) {
    if (!there()) return false;
    hilt = ENTITY::GET_ENTITY_COORDS(g_obj, FALSE);
    tip = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(g_obj, vec(0, 0, 0.18f));
    return true;
}
void grip(const float* a, int n) {
    if (n >= 3) g_rot = vec(a[0], a[1], a[2]);
    if (n >= 6) g_off = vec(a[3], a[4], a[5]);
    if (there()) attach();
}
Object object() { return g_obj; }
void onUnload() {
    if (there()) {
        alignas(16) Entity cell = g_obj;
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&cell));
    }
    g_obj = Object{}, g_shown = false;
}
}  // namespace sf::knife
