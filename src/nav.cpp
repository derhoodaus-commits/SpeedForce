// SpeedForce - roads, water and the way to the waypoint.
#include "lang.h"
#include "common.h"
#include "movement.h"
#include "nav.h"

#include "audio.h"
#include "gamemem.h"
#include "gfx.h"

namespace sf::nav {
namespace {
constexpr uint64_t kClosestNode = 0x34DBCCABDC3002B3ull;   // GET_CLOSEST_VEHICLE_NODE_WITH_HEADING (as Kerosene calls it)
constexpr uint64_t kWaterHeight = 0xD77EC09603574DC0ull;   // GET_WATER_HEIGHT
constexpr uint64_t kWaterNoWaves = 0x5D9D3FC0230C96F5ull;  // GET_WATER_HEIGHT_NO_WAVES (Kerosene's teleport uses it)
bool have(uint64_t id) {
    static uint64_t ids[8];
    static int ok[8], n = 0;
    for (int i = 0; i < n; i++)
        if (ids[i] == id) return ok[i] != 0;
    const bool is = nativeExists(id) != FALSE;
    if (n < 8) ids[n] = id, ok[n] = is, n++;
    return is;
}
}  // namespace

bool nodeNear(const Vector3& at, Vector3& pos, float& heading) {
    if (!have(kClosestNode)) return false;
    alignas(16) float p[8] = {};
    alignas(16) float h[4] = {};
    if (!PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(at, reinterpret_cast<Any>(p), reinterpret_cast<Any>(h), 1, 3.0f, FALSE)) return false;
    if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]) || !std::isfinite(h[0])) return false;
    pos = vec(p[0], p[1], p[2]);
    heading = std::fabs(h[0]) > 6.4f ? h[0] : h[0] / kDeg;  // radians as the game's other headings; degrees if it ever says so
    return true;
}

bool waterAt(float x, float y, float ref, float& out, bool waves) {
    const uint64_t id = waves && have(kWaterHeight) ? kWaterHeight : kWaterNoWaves;
    if (!have(id)) return false;
    const float refs[] = {ref + 3.f, std::max(ref, 0.f) + 40.f};
    for (float r : refs) {
        alignas(16) float h[4] = {};
        const BOOL ok = id == kWaterHeight ? WATER::GET_WATER_HEIGHT(vec(x, y, r), reinterpret_cast<Any>(h))
                                           : WATER::GET_WATER_HEIGHT_NO_WAVES(vec(x, y, r), reinterpret_cast<Any>(h));
        if (!ok) continue;
        if (std::isfinite(h[0]) && h[0] > -50.f && h[0] < 400.f) {
            out = h[0];
            return true;
        }
    }
    return false;
}

bool roadPlace(const Vector3& pos, Vector3& out, float& heading) { return nodeNear(pos, out, heading); }
bool roadHeading(const Vector3& pos, float dir, float speed, float& out) {
    float dx, dy;
    headingDir(dir, dx, dy);
    const float look = clampf(speed * 0.45f, 18.f, 70.f);
    Vector3 np;
    float nh = 0;
    if (!nodeNear(vec(pos.x + dx * look, pos.y + dy * look, pos.z), np, nh)) return false;
    if (std::fabs(wrap180(nh - dir)) > 90.f) nh = wrap180(nh + 180.f);  // a road goes both ways: ours
    float ax, ay;
    headingDir(nh, ax, ay);
    // aim at a point on the road a little past its node
    const float tx = np.x + ax * look * 0.4f - pos.x, ty = np.y + ay * look * 0.4f - pos.y;
    if (tx * tx + ty * ty < 16.f) { out = nh; return true; }
    out = dirHeading(tx, ty);
    if (std::fabs(wrap180(out - dir)) > 100.f) out = nh;
    return true;
}

// ---- the way to the waypoint
namespace {
Guide G;
bool g_have = false, g_arrived = false, g_testOn = false;
float g_tx = 0, g_ty = 0, g_testX = 0, g_testY = 0, g_startDist = 0, g_lastDist = 1e9f;
double g_seenAt = 0, g_nextPoll = 0, g_routeLog = 0;
bool g_routeSeen = false;
float g_testZoom = 0;
bool g_follow = false;     // tests: the run's heading follows the road route
double g_followLog = 0;

// The minimap's zoom for a speed (m/s): what the game does for a driver (1 standing, 0.6 on the move, 0.25 from 40 m/s
// on: game+0xB25F70), without the steps, and further out beyond a car's speeds, so the next turn is on the map in time.
float zoomFor(float v) {
    static const float at[][2] = {{4.f, 1.f}, {14.f, 0.6f}, {40.f, 0.25f}, {97.f, 0.16f}, {139.f, 0.125f}};
    if (v <= at[0][0]) return 1.f;
    for (int i = 1; i < 5; i++)
        if (v <= at[i][0]) return at[i - 1][1] + (at[i][1] - at[i - 1][1]) * (v - at[i - 1][0]) / (at[i][0] - at[i - 1][0]);
    return at[4][1];
}
void followTick(double t, const Vector3& pos) {
    int best = -1, n = 0;
    float bestD = 1e9f;
    Vector3 q;
    for (; n < 600 && gamemem::routePoint(0, n, q); n++) {
        const float d = std::hypot(q.x - pos.x, q.y - pos.y);
        if (d < bestD) bestD = d, best = n;
    }
    if (best < 0) return;
    const float ahead = 8.f + move::speed() * 0.30f;
    Vector3 aim = q;
    for (int i = best; i < n && gamemem::routePoint(0, i, q); i++) {
        aim = q;
        if (std::hypot(q.x - pos.x, q.y - pos.y) >= ahead) break;
    }
    move::setTestHeading(true, std::atan2(-(aim.x - pos.x), aim.y - pos.y) * 57.29578f);
    if (t >= g_followLog) {
        g_followLog = t + 0.5;
        const gamemem::Route r = gamemem::route(0);
        log("nav: follow: %.0f km/h, %.0f m off the line, point %d of %d, %.0f m left, shown %d, crow %.0f m", move::speed() * 3.6f, bestD, best, n, r.length, r.visible, std::hypot(g_tx - pos.x, g_ty - pos.y));
    }
}
void arrived(double t, bool byUs) {
    g_arrived = true;
    wchar_t sub[96] = L"";
    const float secs = static_cast<float>(t - g_seenAt);
    if (g_startDist >= 1000.f) swprintf(sub, 96, L"%.1f km in %.0f s", g_startDist / 1000.f, secs);
    else swprintf(sub, 96, L"%.0f m in %.0f s", g_startDist, secs);
    if (lang::comma())
        for (wchar_t* c = sub; *c; c++)
            if (*c == L'.') *c = L',';
    gfx::banner(TR("banner.arrived", "DESTINATION REACHED"), sub, 2.6, true);
    audio::arrive();
    log("nav: destination reached (%s): %.0f m in %.1f s", byUs ? "within the radius" : "the game took the waypoint away", g_startDist, secs);
    if (g_testOn) g_testOn = false;
    else if (byUs && cfg.navClear && HUD::IS_WAYPOINT_ACTIVE()) {
        HUD::SET_WAYPOINT_OFF();  // as in a car: the waypoint goes when it is reached
        log("nav: waypoint cleared");
    }
}
}  // namespace
const Guide& guide() { return G; }
void guideTick(bool on, double t, const Vector3& pos) {
    gamemem::routeOnFoot(on && cfg.navOn && cfg.navRoad);
    gamemem::minimapZoom(g_testZoom > 0 ? g_testZoom : on && cfg.navOn && cfg.navZoom ? std::pow(zoomFor(move::speed()), cfg.navZoomK) : 1.f);
    if (g_follow && on) followTick(t, pos);
    if (!on || !cfg.navOn) {  // outside the speed mode everything is the game's own
        G = Guide();
        g_have = false;
        return;
    }
    if (t >= g_nextPoll) {
        g_nextPoll = t + 0.1;
        bool have = false;
        float x = 0, y = 0;
        if (g_testOn) have = true, x = g_testX, y = g_testY;
        else if (HUD::IS_WAYPOINT_ACTIVE()) {
            const Vector3 w = MAP::_GET_WAYPOINT_COORDS();
            have = true, x = w.x, y = w.y;
        }
        if (have && (!g_have || std::hypot(x - g_tx, y - g_ty) > 1.f)) {  // a new destination
            g_seenAt = t, g_arrived = false;
            g_startDist = g_lastDist = std::hypot(x - pos.x, y - pos.y);
            g_routeSeen = false, g_routeLog = t + 3.0;
            log("nav: destination at %.0f %.0f, %.0f m away%s", x, y, g_startDist, g_testOn ? " (a test's)" : "");
        } else if (!have && g_have) {
            // gone: taken off the map by hand, or by the game because he is there
            if (!g_arrived && g_lastDist < std::max(60.f, cfg.navRadius * 2.5f)) arrived(t, false);
            else if (!g_arrived) log("nav: the destination was removed %.0f m before it", g_lastDist);
        }
        g_have = have, g_tx = x, g_ty = y;
        G.road = 0;
        if (have && !g_testOn) {
            const gamemem::Route r = gamemem::route(0);
            if (r.ok && r.visible && r.points > 0) G.road = r.length;
            if (r.visible != g_routeSeen) {
                g_routeSeen = r.visible;
                log("nav: the road route is %s %.1f s after the destination: %d points, %.0f m", r.visible ? "shown" : "gone", t - g_seenAt, r.points, r.length);
            } else if (g_routeLog > 0 && t >= g_routeLog && !r.visible) {
                g_routeLog = 0;
                log("nav: no road route after 3 s: slot read %d, kind %d, flags %08x, points %d, length %.0f, calculated %d", r.ok, r.type, r.flags, r.points, r.length, r.ready);
            }
        }
    }
    if (!g_have || g_arrived) {
        G.active = false;
        return;
    }
    G.active = true, G.x = g_tx, G.y = g_ty;
    G.dist = g_lastDist = std::hypot(g_tx - pos.x, g_ty - pos.y);
    if (G.dist < cfg.navRadius && t - g_seenAt > 1.0) {
        arrived(t, true);
        G.active = false;
    }
}

void testCommand(const char* cmd, const float* a, int n) {
    const Ped p = me();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    const std::string c = cmd;
    if (c == "navto") {  // a destination for tests (a script cannot set the map's waypoint)
        g_testOn = n >= 2;
        if (g_testOn) g_testX = a[0], g_testY = a[1];
        g_have = false;
        log("nav: test destination %s", g_testOn ? "set" : "off");
    } else if (c == "navclear") {  // the one call of this that Kerosene does not make: tried on its own
        log("nav: SET_WAYPOINT_OFF, waypoint before %d", HUD::IS_WAYPOINT_ACTIVE());
        HUD::SET_WAYPOINT_OFF();
        log("nav: SET_WAYPOINT_OFF returned, waypoint after %d", HUD::IS_WAYPOINT_ACTIVE());
    } else if (c == "nav") {
        const BOOL wp = HUD::IS_WAYPOINT_ACTIVE();
        const Vector3 w = wp ? MAP::_GET_WAYPOINT_COORDS() : vec(0, 0, 0);
        log("nav: waypoint %d at %.1f %.1f %.1f (%.0f m away); on foot %d", wp, w.x, w.y, w.z, std::hypot(w.x - at.x, w.y - at.y), PED::IS_PED_ON_FOOT(p));
        for (int i = 0; i < 2; i++) {
            const gamemem::Route r = gamemem::route(i);
            log("nav: route slot %d: read %d, kind %d, flags %08x, %d points, %.0f m, calculated %d, shown %d", i, r.ok, r.type, r.flags, r.points, r.length, r.ready, r.visible);
        }
    } else if (c == "mmap") {  // mmap: the values behind the minimap's zoom; mmap F: hold the zoom at F times the game's
        if (n >= 1) g_testZoom = a[0];
        gamemem::logMinimap();
        log("minimap: test factor %.2f, the car's factor %.3f", g_testZoom, gamemem::minimapCarFactor());
    } else if (c == "follow") {  // follow 1, then "go s throttle 0 0": he runs along the road route
        g_follow = n >= 1 && a[0] > 0;
        if (!g_follow) move::setTestHeading(false, 0);
    } else if (c == "navpts") {  // the points of the road route, every Nth
        const int step = n >= 1 ? std::max(1, static_cast<int>(a[0])) : 8;
        Vector3 q;
        for (int i = 0; i < 200 && gamemem::routePoint(0, i * step, q); i++) log("nav: point %d at %.0f %.0f %.1f", i * step, q.x, q.y, q.z);
    } else if (c == "node") {
        Vector3 np;
        float nh = 0;
        const Vector3 q = n >= 2 ? vec(a[0], a[1], n >= 3 ? a[2] : at.z) : at;
        if (nodeNear(q, np, nh)) log("nav node: nearest road node to %.0f %.0f at %.1f %.1f %.1f, heading %.0f, %.0f m away", q.x, q.y, np.x, np.y, np.z, nh, std::hypot(np.x - q.x, np.y - q.y));
        else {
            log("nav node: no road node found");
            for (int type = 0; type <= 5; type++)
                for (int fl = 0; fl <= 1; fl++) {
                    alignas(16) float pp[8] = {};
                    alignas(16) float hh[4] = {};
                    const BOOL ok = PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(q, reinterpret_cast<Any>(pp), reinterpret_cast<Any>(hh), type, 3.0f, fl);
                    log("nav node: type %d flag %d: %d, pos %.1f %.1f %.1f, heading %.3f", type, fl, ok, pp[0], pp[1], pp[2], hh[0]);
                }
        }
    } else if (c == "roadtp") {
        Vector3 np;
        float nh = 0;
        if (!nodeNear(at, np, nh)) return log("nav roadtp: no road node found");
        move::haltForTeleport();
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, vec(np.x, np.y, np.z + 1.0f), FALSE, FALSE, FALSE, 0.f);
        if (n >= 1 && std::fabs(wrap180(nh - a[0])) > 90.f) nh = wrap180(nh + 180.f);
        ENTITY::SET_ENTITY_HEADING(p, nh * kDeg);
        log("nav roadtp: on the road at %.1f %.1f %.1f, heading %.0f", np.x, np.y, np.z, nh);
    } else if (c == "water") {
        float h = 0, h2 = 0;
        const bool w1 = waterAt(at.x, at.y, at.z, h, true), w2 = waterAt(at.x, at.y, at.z, h2, false);
        log("nav water: here %s%.2f (no waves %s%.2f), he is at %.2f; in water %d, swimming %d, submerged %.2f", w1 ? "" : "none ", h, w2 ? "" : "none ", h2, at.z,
            ENTITY::IS_ENTITY_IN_WATER(p), PED::IS_PED_SWIMMING(p), ENTITY::GET_ENTITY_SUBMERGED_LEVEL(p));
        if (n >= 1) {  // along a heading: where the water starts
            float dx, dy;
            headingDir(a[0], dx, dy);
            for (float d = 10.f; d <= 300.f; d += 10.f) {
                float wh = 0;
                const bool w = waterAt(at.x + dx * d, at.y + dy * d, at.z, wh, false);
                if (w) { log("nav water: heading %.0f: water from %.0f m on, surface %.2f", a[0], d, wh); break; }
            }
        }
    }
}
}  // namespace sf::nav
