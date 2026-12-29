// SpeedForce - the police take him for what he is as Flash too (1.0.0).
//
// The cause of "six stars, twenty policemen and nothing happens" (user, 2026-12-26), measured with `labcops`: the game does
// send its cars, but the policemen in them do not know Flash for the one they look for. Two of them sat in their car
// 35 m from him, nothing between, three stars, for half a minute. As Jason, at the same place with the same stars, both had
// him as their target after a second. (What they compare is what a witness would tell: hair, face, clothes. The figure
// of another model has none of the game's.) A policeman who already fights him does stay on him through the change, after
// shooting for a while at Jason, who is parked under the road.
//
// So the mod does the recognising: whoever of the police sees him while he has stars is given him as the target.
#include "police.h"
#include "make.h"
#include "collide.h"
#include "hurt.h"

#include "movement.h"
#include "nav.h"
#include "swap.h"
#include "wanted.h"

#include <cmath>
#include <cstring>

namespace sf::police {
namespace {
struct Cop {
    Entity e;
    double saw = -100, told = -100;
    bool set = false, before = false;  // made ready for this number of stars; ... for another one before
};
std::vector<Cop> g_cops;
double g_next = 0, g_spotted = 0;
int g_pretend = 0;  // tests: so many stars, whatever the game says
int g_stars = 0, g_told = 0;

Cop& cop(const Entity& e) {
    for (Cop& c : g_cops)
        if (same(c.e, e)) return c;
    g_cops.push_back({e});
    return g_cops.back();
}
// How he fights: the more stars, the harder. The numbers are this game's own (Kerosene's research, MIT:
// tools/re/combat/behaviour_flags_1794606036.txt), not GTA V's. The one that matters is 13, CanArrest: with it a
// policeman puts his gun away, walks up to him and arrests him, at six stars too, instead of firing one shot (measured).
void prepare(const Ped& e, int stars) {
    static const int on[] = {6, 7, 17, 19, 23, 43, 61, 75, 87, 102, 113, 115, 152};
    // best weapon, always fights, follows on foot, takes a car, fists against guns, never flees, shoots from cars, gets out, does not tackle, cover, ...
    static const int off[] = {8, 13, 15, 22, 64, 65, 90, 161};  // flees, arrests, is overwhelmed, executes, flees ..., is cowed without a weapon
    for (const int a : on) PED::SET_PED_COMBAT_ATTRIBUTES(e, a, TRUE);
    for (const int a : off) PED::SET_PED_COMBAT_ATTRIBUTES(e, a, FALSE);
    PED::SET_PED_COMBAT_ATTRIBUTES(e, 16, stars >= 4);  // charges
    PED::SET_PED_COMBAT_ATTRIBUTES(e, 38, stars >= 5);  // does not flinch
    PED::SET_PED_COMBAT_ATTRIBUTES(e, 76, stars < 2);   // keeps his distance (without it he walks up to him in the end and arrests him with his hands)
    if (stars < 2) PED::SET_COMBAT_FLOAT(e, 44, 8.f);   // ... this far
    PED::SET_COMBAT_FLOAT(e, 8, 0.f);                   // the last one stays too
    // One star: they are after him, on foot and by car, and close in with the gun out, but do not fire (user, 2026-12-26: "from 1 star
    // on they chase me, from 2-3 on they shoot"). From two stars on they shoot.
    PED::SET_COMBAT_FLOAT(e, 30, stars < 2 ? 1.f : 70.f + 12.f * stars);  // how far he shoots
    PED::SET_COMBAT_FLOAT(e, 55, stars < 2 ? 12.f : 20.f + 6.f * stars);   // from here on he stands and shoots
    PED::SET_PED_TARGET_LOSS_RESPONSE(e, 1);            // never loses him
    PED::SET_PED_COMBAT_ABILITY(e, stars >= 4 ? 2 : 1);
    PED::SET_PED_COMBAT_RANGE(e, stars >= 5 ? 3 : stars >= 3 ? 2 : 1);
    PED::SET_PED_COMBAT_MOVEMENT(e, 2);
    PED::SET_PED_ACCURACY(e, 20 + 8 * stars);
    PED::SET_PED_SHOOT_RATE(e, stars < 2 ? 0 : 200 + 130 * stars);
}
}  // namespace

bool isCop(const Entity& e) {
    static const uint32_t kCop = joaat("COP");
    return static_cast<uint32_t>(PED::GET_PED_RELATIONSHIP_GROUP_HASH(e)) == kCop;
}

namespace {
uint32_t g_dice = 0x2F6E2B1u;
float dice() {
    g_dice ^= g_dice << 13, g_dice ^= g_dice >> 17, g_dice ^= g_dice << 5;
    return (g_dice & 0xFFFFFF) / 16777216.f;
}
}  // namespace
// ---- crimes: what he does with his powers the game does not see as his (not one star for a murder with the vibrating hand, measured). So the mod
// keeps the book: a policeman who sees it reports it at once, anybody else needs a few seconds for the call and has to
// live that long. Nobody there: nobody calls. Time runs with the world, in the slow world the call takes as long as it takes.
namespace {
struct Victim { Entity e; int weight; double t; };
struct Caller { Entity e; double left; int weight; };
std::vector<Victim> g_victims;
std::vector<Caller> g_callers;
std::vector<Victim> g_news;  // to be looked at in the next tick
double g_heat = 0;           // what the police know of
double g_heatT = 0;
int g_crimes = 0;
int starsFor(double heat) { return heat >= 34 ? 6 : heat >= 23 ? 5 : heat >= 14 ? 4 : heat >= 8 ? 3 : heat >= 4 ? 2 : heat >= 1 ? 1 : 0; }
void known(double weight, const char* from) {
    static const double floor_[7] = {0, 1, 4, 8, 14, 23, 34};
    const int is = wanted::level();
    g_heat = std::max(g_heat, floor_[std::max(0, std::min(6, is))]) + weight, g_heatT = now();  // stars he has already count
    const int to = std::min(cfg.policeMax, starsFor(g_heat));
    if (cfg.test || to > is) log("police: %s reports him (%.0f on his account): %d stars, were %d", from, g_heat, std::max(is, to), is);
    if (to > is) wanted::set(to);
}
}  // namespace
void pretend(int stars) { g_pretend = stars; }
void pardon() { g_heat = 0, g_victims.clear(), g_callers.clear(), g_news.clear(); }
void crime(const Entity& e, int weight) {
    if (!cfg.police || !cfg.policeCrimes || !e.valid() || !ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::IS_ENTITY_A_PED(e) || same(e, me())) return;
    int had = 0;
    for (Victim& v : g_victims)
        if (same(v.e, e)) {
            if (v.weight >= weight) return;  // each of them counts once, by the worst that was done to him
            had = v.weight, v.weight = weight;
        }
    const double t = now();
    if (!had) {
        if (g_victims.size() >= 64) g_victims.erase(g_victims.begin());
        g_victims.push_back({e, weight, t});
    }
    g_news.push_back({e, (weight - had) * (isCop(e) ? 2 : 1), t});
    g_crimes++;
}
namespace {
void crimes(double t, double dt) {
    const double passed = dt * move::worldScale();
    if (!g_news.empty()) {
        std::vector<Entity> all;
        people(all, 70.f);
        const Ped p = me();
        int weight = 0;
        for (const Victim& v : g_news) weight += v.weight;
        bool cop_ = false;
        const Entity* who = nullptr;
        float best = 1e9f;
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        for (const Entity& e : all) {
            if (ENTITY::IS_ENTITY_DEAD(e) || !PED::IS_PED_HUMAN(e) || swap::isOwn(e)) continue;
            bool victim = false, calls = false;
            for (const Victim& v : g_victims) victim = victim || same(v.e, e);
            for (const Caller& c : g_callers) calls = calls || same(c.e, e);
            if (victim || calls) continue;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            const float d = std::sqrt((q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y));
            if (d > 12.f && !ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(e, p, 17, TRUE)) continue;
            if (isCop(e)) { cop_ = true; break; }
            if (d < best) best = d, who = &e;
        }
        if (cop_) known(weight, "a policeman who saw it");
        else if (who && g_callers.size() < 6) {
            g_callers.push_back({*who, 3.5 + 3.0 * dice(), weight});
            if (cfg.test || g_crimes < 6) log("police: a witness %.0f m away takes out the phone (%d on it)", best, weight);
        } else if (!g_callers.empty()) g_callers.back().weight += weight;
        else if (cfg.test) log("police: nobody saw it (%d on it, %zu people near)", weight, all.size());
        g_news.clear();
    }
    for (size_t i = 0; i < g_callers.size();) {
        Caller& c = g_callers[i];
        const bool gone = !c.e.valid() || !ENTITY::DOES_ENTITY_EXIST(c.e), dead = !gone && ENTITY::IS_ENTITY_DEAD(c.e);
        c.left -= passed;
        if (dead || c.left <= 0) {
            if (!dead) known(c.weight, gone ? "a witness who got away" : "a witness");
            else if (cfg.test) log("police: the witness is dead before the call was made");
            g_callers[i] = g_callers.back(), g_callers.pop_back();
        } else ++i;
    }
    if (g_heat > 0 && wanted::level() == 0 && t - g_heatT > 45.0) g_heat = 0, g_victims.clear();  // forgotten
}
}  // namespace

// ---- reinforcements: the game's own dispatch is slow with Flash, sometimes nobody comes for a minute (measured). A second
// script of the mod's makes them (creating a car takes several frames, and he must not stand still for it meanwhile).
namespace {
uint64_t rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
uint64_t mix(uint64_t k) {
    k ^= k >> 33, k *= 0xff51afd7ed558ccdull, k ^= k >> 33, k *= 0xc4ceb9fe1a85ec53ull;
    return k ^ (k >> 33);
}
}  // namespace
// the game's 64-bit key of a model: the low half of MurmurHash3_x64_128 of its name (Kerosene's finding, MIT)
uint64_t modelKey(const char* name) {
    const uint8_t* d = reinterpret_cast<const uint8_t*>(name);
    const size_t len = std::strlen(name);
    const uint64_t c1 = 0x87c37b91114253d5ull, c2 = 0x4cf5ad432745937full;
    uint64_t h1 = 0, h2 = 0;
    size_t i = 0;
    for (; i + 16 <= len; i += 16) {
        uint64_t k1, k2;
        std::memcpy(&k1, d + i, 8), std::memcpy(&k2, d + i + 8, 8);
        k1 *= c1, k1 = rotl(k1, 31), k1 *= c2, h1 ^= k1, h1 = rotl(h1, 27), h1 += h2, h1 = h1 * 5 + 0x52dce729;
        k2 *= c2, k2 = rotl(k2, 33), k2 *= c1, h2 ^= k2, h2 = rotl(h2, 31), h2 += h1, h2 = h2 * 5 + 0x38495ab5;
    }
    uint64_t k1 = 0, k2 = 0;
    const size_t rest = len & 15;
    for (size_t k = rest; k > 8; k--) k2 ^= uint64_t(d[i + k - 1]) << (8 * (k - 9));
    if (rest > 8) k2 *= c2, k2 = rotl(k2, 33), k2 *= c1, h2 ^= k2;
    for (size_t k = std::min<size_t>(rest, 8); k > 0; k--) k1 ^= uint64_t(d[i + k - 1]) << (8 * (k - 1));
    if (rest > 0) k1 *= c1, k1 = rotl(k1, 31), k1 *= c2, h1 ^= k1;
    h1 ^= len, h2 ^= len, h1 += h2, h2 += h1, h1 = mix(h1), h2 = mix(h2);
    return h1 + h2;
}
namespace {
struct Unit {
    Vehicle car;
    std::vector<Ped> men;
    double born = 0, near_ = 0;
};
std::vector<Unit> g_units;
int g_alive = 0;            // policemen within reach of him, the game's and ours
double g_since = 0;         // since when he is wanted
double g_seen = 0;          // when a policeman saw him last
double g_nextUnit = 0;
bool g_making = false;
Vector3 g_way{};            // how he moves, m/s
void letGo(Entity e, bool away) {
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) return;
    alignas(16) Entity cell = e;
    if (away) ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&cell));
    else ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&cell));
}
int wantedMen(int stars) {
    static const int n[7] = {0, 2, 4, 7, 10, 14, 18};
    return static_cast<int>(n[std::max(0, std::min(6, stars))] * cfg.policeStrength + 0.5f);
}
bool place(Vector3& pos, float& heading) {
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    const float speed = std::sqrt(g_way.x * g_way.x + g_way.y * g_way.y);
    const float lead = std::min(260.f, speed * 3.5f);  // he runs: ahead of him, where he will be
    const Vector3 c = vec(at.x + (speed > 1.f ? g_way.x / speed * lead : 0.f), at.y + (speed > 1.f ? g_way.y / speed * lead : 0.f), at.z);
    for (int i = 0; i < 20; i++) {
        const float a = dice() * 6.2832f, r = 65.f + dice() * 60.f;
        Vector3 q;
        float h;
        const Vector3 raw = vec(c.x + std::cos(a) * r, c.y + std::sin(a) * r, c.z);
        if (i < 9) {
            if (!nav::nodeNear(raw, q, h)) continue;
        } else {  // no road near him (an airfield, a beach): across the field then
            float gz = 0, wz = 0;
            if (!collide::ground(raw.x, raw.y, at.z + 25.f, at.z - 30.f, 1e9f, 0, me(), gz)) continue;
            if (nav::waterAt(raw.x, raw.y, gz, wz, false) && wz > gz - 0.2f) continue;
            q = vec(raw.x, raw.y, gz), h = dirHeading(at.x - raw.x, at.y - raw.y);
        }
        const float d = std::sqrt((q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y)), dc = std::sqrt((q.x - c.x) * (q.x - c.x) + (q.y - c.y) * (q.y - c.y));
        if (d < 50.f || dc > 190.f || std::fabs(q.z - at.z) > 40.f) continue;
        if (d < 110.f && CAM::IS_SPHERE_VISIBLE(vec(q.x, q.y, q.z + 1.f), 3.f) && i % 9 < 6) continue;  // not before his eyes
        bool taken = false;
        for (const Unit& u : g_units)
            if (ENTITY::DOES_ENTITY_EXIST(u.car)) {
                const Vector3 o = ENTITY::GET_ENTITY_COORDS(u.car, FALSE);
                taken = taken || (o.x - q.x) * (o.x - q.x) + (o.y - q.y) * (o.y - q.y) < 90.f;
            }
        if (taken) continue;
        const float hx = -std::sin(h), hy = std::cos(h);  // facing him
        if (hx * (at.x - q.x) + hy * (at.y - q.y) < 0) h += 3.14159f;
        pos = q, heading = h;
        return true;
    }
    return false;
}
struct Model { const char* car; uint32_t preset[4]; int men, from; };
const Model kCars[] = {
    {"lowline", {0x25A217E7u, 0xFEB8CA15u, 0xF8C7DE61u, 0xA8CE1EF9u}, 2, 1},
    {"stanierg2", {0x8BDE041Cu, 0x2CA274DEu, 0x7F8AE636u, 0xD75192A7u}, 2, 1},
    {"buffalo6", {0x845C4327u, 0x84F29776u, 0x6FCFC207u, 0x845C4327u}, 2, 2},
    {"granger", {0xF6263CCAu, 0xF6263CCAu, 0xF6263CCAu, 0xF6263CCAu}, 4, 4},
    {"riot", {0x0948AC66u, 0x178648E1u, 0x07EC61DCu, 0x0948AC66u}, 4, 5},
};
void makeUnit(int stars) {
    Vector3 q;
    float h;
    if (!place(q, h)) {
        static int n = 0;
        if (cfg.test && n++ < 30) log("police: no road for a car near him");
        return;
    }
    int pick = 0;
    for (int i = 0; i < 8; i++) {
        pick = static_cast<int>(dice() * 5.f) % 5;
        if (stars >= kCars[pick].from && (stars < 5 || pick >= 2 || dice() < 0.3f)) break;
        pick = stars >= 5 ? 2 : 0;
    }
    const Model& m = kCars[pick];
    const bool swat = pick >= 3;
    Unit u;
    u.born = u.near_ = now();
    if (!make::vehicle(modelKey(m.car), vec(q.x, q.y, q.z + 0.4f), h, &u.car) || !u.car.valid()) return log("police: the game made no %s", m.car);
    vh::invoke<void>(0x6641A3E95C5A9BCFull, u.car, static_cast<uint64_t>(m.preset[static_cast<int>(dice() * 4.f) & 3]));  // the police version of the car
    VEHICLE::SET_VEHICLE_ENGINE_ON(u.car, TRUE, TRUE, FALSE);
    static const char* const men[] = {"s_m_x_vc_policedispatch_00", "s_f_x_vc_policedispatch_00", "s_m_x_vd_policedispatch_00", "s_f_x_vd_policedispatch_00"};
    for (int i = 0; i < m.men; i++) {
        if (!ENTITY::DOES_ENTITY_EXIST(u.car)) break;
        Ped p{};
        if (!make::ped(modelKey(swat ? "s_m_x_aa_armoredswat_00" : men[static_cast<int>(dice() * 4.f) & 3]), vec(q.x + 2.5f, q.y + 2.5f, q.z + 1.f + i), h, &p) || !p.valid()) break;
        PED::SET_PED_INTO_VEHICLE(p, u.car, i - 1);
        const uint32_t gun = swat ? (dice() < 0.6f ? 0x298D4E30u : 0x9B877501u) : stars >= 3 && dice() < 0.45f ? (dice() < 0.5f ? 0xF238661Cu : 0x298D4E30u) : 0x5875B5DCu;
        make::weapon(p, gun);
        if (!ENTITY::DOES_ENTITY_EXIST(p)) break;
        prepare(p, stars);
        PED::REGISTER_TARGET(p, me(), TRUE);
        TASK::TASK_COMBAT_PED(p, me(), 0, 0, 0, 0);
        u.men.push_back(p);
    }
    g_units.push_back(u);
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    static int told = 0;
    if (told++ < 40) log("police: %s with %zu men on its way, %.0f m from him (%d stars, %d near him, group %08x)", m.car, u.men.size(),
        std::sqrt((q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y)), stars, g_alive, u.men.empty() ? 0 : static_cast<uint32_t>(PED::GET_PED_RELATIONSHIP_GROUP_HASH(u.men[0])));
}
void clearUnits(double t) {
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
    for (size_t i = 0; i < g_units.size();) {
        Unit& u = g_units[i];
        bool near_ = false, living = false, seen = false;
        const auto look = [&](const Entity& e, bool man) {
            if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) return;
            const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
            near_ = near_ || (q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y) < 230.f * 230.f;
            seen = seen || ENTITY::IS_ENTITY_ON_SCREEN(e);
            living = living || (man && !ENTITY::IS_ENTITY_DEAD(e));
        };
        look(u.car, false);
        for (const Ped& p : u.men) look(p, true);
        if (near_ && living && g_stars > 0) u.near_ = t;
        const double gone = t - u.near_;
        if (gone > (g_stars > 0 ? near_ ? 45.0 : 6.0 : 12.0)) {
            for (const Ped& p : u.men) letGo(p, !near_ && !seen);
            letGo(u.car, !near_ && !seen);
            g_units[i] = g_units.back(), g_units.pop_back();
        } else ++i;
    }
}
}  // namespace
void backupMain() {
    for (;;) {
        scriptWait(300);
        make::warm();
        const double t = now();
        clearUnits(t);
        if (!cfg.police || !cfg.policeBackup || g_stars <= 0 || t < g_nextUnit || move::worldScale() < 0.6f) continue;
        int ours = 0;  // still on their way
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me(), FALSE);
        for (const Unit& u : g_units)
            for (const Ped& p : u.men)
                if (ENTITY::DOES_ENTITY_EXIST(p) && !ENTITY::IS_ENTITY_DEAD(p)) {
                    const Vector3 q = ENTITY::GET_ENTITY_COORDS(p, FALSE);
                    ours += (q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y) > 170.f * 170.f;
                }
        static const float wait[7] = {99, 14, 9, 6, 5, 4, 3};
        if (t - g_seen > 25.0 || g_alive + ours >= wantedMen(g_stars) || t - g_since < wait[g_stars] * 0.6f || g_units.size() >= 12) continue;
        g_nextUnit = t + wait[g_stars];
        g_making = true;
        makeUnit(g_stars);
        g_making = false;
    }
}
uint64_t keyOf(const char* model) { return modelKey(model); }
void onUnload() {
    for (Unit& u : g_units) {
        for (const Ped& p : u.men) letGo(p, true);
        letGo(u.car, true);
    }
    g_units.clear();
    hurt::onUnload();
}

void reading(double t);
// do the mod's orders hold? With the speed mode always; without it from three stars on
bool after(int stars) { return cfg.police && (swap::isFlash() || move::active() || (cfg.policeNormal && stars >= 3)); }
void tick(double t) {
    reading(t);
    if (g_stars > 0)
        for (const Cop& c : g_cops)
            if (ENTITY::DOES_ENTITY_EXIST(c.e) && PED::IS_PED_SHOOTING(c.e)) hurt::shotFrom(ENTITY::GET_ENTITY_COORDS(c.e, FALSE));
    hurt::tick(t);
    static double before = 0;
    if (cfg.police && cfg.policeCrimes) crimes(t, std::min(0.2, std::max(0.0, t - before)));
    before = t;
    if (t < g_next) return;
    g_next = t + 0.4;
    const Ped p = me();
    const int real = wanted::level(), stars = after(real) ? (g_pretend && real ? g_pretend : real) : 0;
    if (stars != g_stars) {
        if (cfg.test) log("police: stars %d -> %d (score %d)", g_stars, stars, static_cast<int>(LAW::GET_WANTED_SCORE(p)));
        if (stars == 0) log("police: over, %d orders given", g_told), g_told = 0;
        for (Cop& c : g_cops) c.set = false;
        if (g_stars == 0) g_since = g_seen = t;
        g_stars = stars;
    }
    if (stars == 0 || !p.valid() || ENTITY::IS_ENTITY_DEAD(p)) return g_cops.clear();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    std::vector<Entity> all;
    people(all, 180.f);
    const Ped own = swap::own();
    static Vector3 was{};
    static double wasT = 0;
    if (t > wasT && t - wasT < 2.0) g_way = vec((at.x - was.x) / static_cast<float>(t - wasT), (at.y - was.y) / static_cast<float>(t - wasT), 0.f);
    was = at, wasT = t;
    bool seen = false;
    int alive = 0;
    for (const Entity& e : all) {
        if (!isCop(e) || ENTITY::IS_ENTITY_DEAD(e)) continue;
        alive++;
        Cop& c = cop(e);
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        const float d = std::sqrt((q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y));
        if (d < 12.f || (d < 60.f + 20.f * stars && ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(e, p, 17, TRUE))) c.saw = t, seen = true;
        if (t - c.saw > 10.0) continue;
        if (own.valid() && PED::IS_PED_IN_COMBAT(e, own)) PED::_REMOVE_TARGET(e, own);
        // (whoever is after him already goes on as he began, a new number of stars or not: 25 s at two stars without a shot,
        // measured. So the order is given anew when they change.)
        const bool anew = !c.set && (c.before || PED::IS_PED_IN_COMBAT(e, p));
        if (!c.set) prepare(e, stars), c.set = c.before = true;
        if (anew) {
            if (!PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE)) TASK::CLEAR_PED_TASKS(e, TRUE, FALSE);
        } else if (PED::IS_PED_IN_COMBAT(e, p) || t - c.told < 2.0) continue;
        PED::REGISTER_TARGET(e, p, TRUE);
        TASK::TASK_COMBAT_PED(e, p, 0, 0, 0, 0);
        c.told = t;
        if (g_told++ < 3) log("police: a policeman %.0f m away sees him: he is his target now", d);
    }
    g_alive = alive;
    if (seen) g_seen = t;
    if (seen && t - g_spotted > 1.5) g_spotted = t, PLAYER::REPORT_POLICE_SPOTTED_PLAYER(p, 1);
    for (size_t i = 0; i < g_cops.size();) {
        if (!ENTITY::DOES_ENTITY_EXIST(g_cops[i].e) || ENTITY::IS_ENTITY_DEAD(g_cops[i].e)) g_cops[i] = g_cops.back(), g_cops.pop_back();
        else ++i;
    }
}

// Everybody within RADIUS. The game's own list ends at the 16 nearest, and passers-by fill that: so the lists of others are
// read too (their nearest 16), beginning with whoever stands nearest to points around him.
void people(std::vector<Entity>& out, float radius) {
    const Ped self = me();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(self, FALSE);
    const auto add = [&](const Entity& e) {
        if (!e.valid() || same(e, self) || out.size() >= 96) return;
        for (const Entity& o : out)
            if (same(o, e)) return;
        if (!ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::IS_ENTITY_A_PED(e)) return;
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        if ((q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y) > radius * radius) return;
        out.push_back(e);
    };
    const auto listOf = [&](const Ped& p) {
        alignas(16) uint64_t buf[8] = {};
        PED::GET_PED_NEARBY_PEDS(p, reinterpret_cast<Any>(buf), -1);
        const uint64_t arr = buf[0];
        if (arr < 0x10000) return;
        const uint64_t n = std::min<uint64_t>(reinterpret_cast<const uint64_t*>(arr)[2], 64);
        for (uint64_t i = 0; i < n; i++) {
            Entity e;
            std::memcpy(&e, reinterpret_cast<const void*>(arr + 40 + i * 16), 16);
            add(e);
        }
    };
    listOf(self);
    for (int i = 0; i < 16; i++) {
        const float r = radius * (i < 8 ? 0.30f : 0.70f), a = i * 0.785398f;
        alignas(16) Entity e{};
        if (PED::GET_CLOSEST_PED(vec(at.x + r * std::cos(a), at.y + r * std::sin(a), at.z), radius * 0.30f, TRUE, TRUE, reinterpret_cast<Any>(&e), FALSE, FALSE, FALSE, FALSE)) add(e);
    }
    const size_t seeds = out.size();
    for (size_t i = 0; i < seeds && i < 24; i++) listOf(out[i]);
}
// For tests (`cops SECONDS`): what every policeman near him is about, once a second.
double g_copsUntil = 0, g_copsNext = 0;
float g_copsRadius = 90.f;
bool g_refill = false;  // ... he can be hurt, and what he loses is given back at once: so the hits are counted without his dying
int g_hitsAll = 0, g_shotsAll = 0, g_dmgAll = 0, g_countWas = 0;

double g_copsFrom = 0, g_firstShot = 0, g_firstHit = 0;
void watch(float sec, float radius, bool refill) {
    g_copsRadius = radius, g_copsFrom = now(), g_copsUntil = now() + sec, g_copsNext = 0, g_refill = refill;
    g_hitsAll = g_shotsAll = g_dmgAll = 0, g_firstShot = g_firstHit = 0, g_countWas = hurt::count();
}
void reading(double t) {
    if (t > g_copsUntil) {
        if (g_copsFrom > 0) {
            log("cops: over after %.0f s: %d shots seen, the first after %.1f s; %d bullets hit him; %d hits on his health (%d damage), the first after %.1f s", t - g_copsFrom, g_shotsAll, g_firstShot > 0 ? g_firstShot - g_copsFrom : -1.0,
                hurt::count() - g_countWas, g_hitsAll, g_dmgAll, g_firstHit > 0 ? g_firstHit - g_copsFrom : -1.0);
            g_copsFrom = 0;
            if (g_refill) ENTITY::SET_ENTITY_INVINCIBLE(me(), TRUE);
        }
        return;
    }
    static int shots = 0, hits = 0, hp = 0;  // (IS_PED_SHOOTING is true for the one frame of the shot: asked once a second it saw none)
    static std::vector<Entity> last;
    for (const Entity& e : last)
        if (ENTITY::DOES_ENTITY_EXIST(e) && PED::IS_PED_SHOOTING(e)) shots++, g_shotsAll++, g_firstShot = g_firstShot > 0 ? g_firstShot : t;
    int h = ENTITY::GET_ENTITY_HEALTH(me());
    if (g_refill) ENTITY::SET_ENTITY_INVINCIBLE(me(), FALSE), ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me(), TRUE);
    if (h < hp) {
        hits++, g_hitsAll++, g_dmgAll += hp - h, g_firstHit = g_firstHit > 0 ? g_firstHit : t;
        if (g_refill && h > 0) h = ENTITY::GET_ENTITY_MAX_HEALTH(me(), FALSE), ENTITY::SET_ENTITY_HEALTH(me(), h, Entity{}, FALSE, FALSE);
    }
    hp = h;
    if (t < g_copsNext) return;
    g_copsNext = t + 1.0;
    const Ped p = me();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    std::vector<Entity> all;
    people(all, g_copsRadius);
    const size_t foot = all.size();
    last.clear();
    for (const Entity& e : all)
        if (isCop(e)) last.push_back(e);
    std::vector<Entity> cars;
    collide::nearby(true, cars);
    std::string groups;
    int cops = 0, fight = 0, shoot = shots, see = 0, others = 0;
    shots = 0;
    std::string rows;
    for (const Entity& e : all) {
        if (!ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_DEAD(e)) continue;
        const uint32_t g = static_cast<uint32_t>(PED::GET_PED_RELATIONSHIP_GROUP_HASH(e));
        const bool gun = WEAPON::IS_PED_ARMED(e, 4);
        if (!isCop(e) && !gun) {
            char b[12];
            snprintf(b, sizeof b, " %08x", g);
            if (groups.find(b) == std::string::npos && groups.size() < 90) groups += b;
            others++;
            continue;
        }
        const Vector3 q = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        const bool f = PED::IS_PED_IN_COMBAT(e, p), any = PED::IS_PED_IN_COMBAT(e, Entity{}), sh = PED::IS_PED_SHOOTING(e), s = PED::CAN_PED_IN_COMBAT_SEE_TARGET(e, p);
        const bool los = ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(e, p, 17, TRUE);
        const Entity tg = PED::GET_CURRENT_TARGET_FOR_PED(e);
        cops++, fight += f, see += los;
        if (rows.size() < 900) {
            char b[160];
            snprintf(b, sizeof b, " | %08x %.0fm f%d a%d s%d see%d los%d t%s rel%d thr%d gun%d car%d", g, std::sqrt((q.x - at.x) * (q.x - at.x) + (q.y - at.y) * (q.y - at.y)), f, any, sh, s, los,
                     !tg.valid() ? "-" : same(tg, p) ? "ME" : swap::isOwn(tg) ? "OWN" : "other", static_cast<int>(static_cast<uint32_t>(PED::GET_RELATIONSHIP_BETWEEN_PEDS(e, p)) & 0xFFFF),
                     PED::IS_PED_RESPONDING_TO_THREAT(e), gun, PED::IS_PED_IN_ANY_VEHICLE(e, FALSE, FALSE, FALSE));
            rows += b;
        }
    }
    log("cops: %d stars, health %d, my group %08x, incident %d seen %.1f s ago | %d cops, %d fight me, %d shoot, %d hits, %d see me, %d other people (%zu on foot, %zu cars, groups%s)%s", wanted::level(), ENTITY::GET_ENTITY_HEALTH(p),
        static_cast<uint32_t>(PED::GET_PED_RELATIONSHIP_GROUP_HASH(p)), LAW::IS_LAW_INCIDENT_ACTIVE(p, 0, FALSE), LAW::_GET_TIME_SINCE_LAST_SEEN_BY_LAW(p, 0, FALSE), cops, fight, shoot, hits, see, others, foot, cars.size(), groups.c_str(), rows.c_str());
}
}  // namespace sf::police
