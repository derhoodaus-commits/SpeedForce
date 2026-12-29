// SpeedForce - speed camera: at speed a wider field of view, the camera a little further back and motion blur, eased in
// and out with the speed (user, 2026-12-20: the legs can't move faster, so sell the speed with the camera).
//
// A script camera that copies the game's camera each tick: the rotation (the player still turns it with the mouse or
// the right stick) and the field of view, widened. Its position is attached to Flash with a world-axis offset along the
// look direction, so the game moves it with him every frame: our ticks miss frames, and a camera set only on our ticks
// fell behind by metres at 500 km/h.
#include "common.h"
#include "movement.h"
#include "gamemem.h"
#include "prof.h"
#include "wall.h"
#include "slide.h"

namespace sf::cam {
namespace {
constexpr Hash kScriptedCamera = 0x019286A9;  // joaat("DEFAULT_SCRIPTED_CAMERA"), as VicePeds uses it
int g_cam = -1;
float g_k = 0.f;      // 0..1, how much of the effect is on (eased)
// 0.9.0: the distance has a measure of its own. It is all there early (distance_full_kmh), and it stays for a while
// after the speed drops (hold): running into something no longer brings the camera rushing in (user, 2026-12-20).
float g_kd = 0.f;
double g_dropAt = -1;  // since when the speed asks for less distance than there is
float g_dist = 4.f;   // the game's camera distance, learned while it renders
bool g_logged = false;
float g_lowFor = 0.f;
bool g_smooth = true;  // how long the effect has been (almost) off
// Ctrl+F9 steps through three states while the game runs, so the player can see at once whether the speed camera or its
// blur is what makes the picture flicker and go soft at speed (2026-12-20): -1 as the INI says, 0 on without blur,
// 1 on with full blur, 2 off (the game's own camera).
int g_override = -1;
int g_trial = 0;  // (tests, see hand)
bool enabled() { return !(g_trial & 256) && (g_override < 0 ? cfg.camEnabled : g_override != 2); }
float blur() { return g_override < 0 ? cfg.camBlur : g_override == 1 ? 1.f : 0.f; }

float toRad(float v) { return camUnits() == 1 ? v * kDeg : v; }

// Phase 8: the camera hangs on Flash, and Flash rides a carrier that bounces on its springs and is pulled to the ground
// by us: every bump moved the whole picture up and down, at 300 km/h many times a second. The camera now follows a
// smoothed height instead: a filter that keeps up with slopes (it tracks height and climb rate) but not with bumps.
float g_zs = 0, g_vzs = 0;       // the smoothed height and its rate
bool g_zsHave = false;
float g_prevRaw[2], g_prevCam[2];
double g_shakeRaw = 0, g_shakeCam = 0;
int g_shakeN = 0;
double g_nextShakeLog = 0;
float smoothHeight(float z, float dt) {
    if (!g_zsHave || std::fabs(z - g_zs) > 1.5f) {
        g_zs = z, g_vzs = 0, g_zsHave = true;
        g_prevRaw[0] = g_prevRaw[1] = g_prevCam[0] = g_prevCam[1] = z;
        return z;
    }
    const float a = 1.f - std::exp(-dt / std::max(0.02f, cfg.camHeightTime));
    const float b = a * a / (2.f - a);
    g_zs += g_vzs * dt;
    const float r = z - g_zs;
    g_zs += a * r;
    g_vzs += b * r / dt;
    // how much the height jerks from frame to frame, before and after (for the log)
    g_shakeRaw += std::fabs(z - 2 * g_prevRaw[0] + g_prevRaw[1]);
    g_shakeCam += std::fabs(g_zs - 2 * g_prevCam[0] + g_prevCam[1]);
    g_shakeN++;
    g_prevRaw[1] = g_prevRaw[0], g_prevRaw[0] = z;
    g_prevCam[1] = g_prevCam[0], g_prevCam[0] = g_zs;
    return g_zs;
}

struct WallView {
    float k = 0;              // 0 the camera of the ground .. 1 the wall's (eased)
    bool was = false;
    float gy0 = 0, gp0 = 0;   // the game's camera when he got onto the wall (degrees)
    float yaw = 0, pitch = 0, roll = 0;  // as shown (degrees)
    bool have = false;
    float dist = 0;           // as shown (a wall behind the camera shortens it)
    double offT = -10;
} W;
double g_easeUntil = 0;  // the game is blending from our camera back to its own until then (see easingOut)
void release(bool ease) {
    if (g_cam < 0) return;
    if (CAM::DOES_CAM_EXIST(g_cam)) {
        // the blend's time is the game's: in the speedster's slowed world 400 ms took 4 real seconds, and for all of
        // them neither camera counted as rendering, so the mod took the player for out of control (0.9.0, user's log)
        const float ts = move::worldScale();
        const int ms = ease ? std::max(1, static_cast<int>(400 * ts)) : 0;
        if (CAM::IS_CAM_RENDERING(g_cam)) {
            CAM::RENDER_SCRIPT_CAMS(FALSE, ease ? TRUE : FALSE, ms, TRUE, FALSE, 0);
            g_easeUntil = ease ? now() + 0.55 : 0;
        }
        CAM::DESTROY_CAM(g_cam, FALSE);
    }
    g_cam = -1;
    g_zsHave = false;
    W = WallView{};
    setCamTurn(0.f);
    log("camera: speed camera off");
}

const char* blockReason(const Ped& p) {
    if (!enabled()) return "disabled";
    if (ENTITY::IS_ENTITY_DEAD(p)) return "dead";
    if (PED::GET_VEHICLE_PED_IS_USING(p, FALSE).valid()) return "in a vehicle";
    if (CAM::IS_SCREEN_FADED_OUT()) return "faded out";
    if (CAM::IS_AIM_CAM_ACTIVE()) return "aiming";
    if (CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(FALSE, FALSE, FALSE)) return "first person";
    return nullptr;
}
bool blocked(const Ped& p) {
    return !enabled() || ENTITY::IS_ENTITY_DEAD(p) || PED::GET_VEHICLE_PED_IS_USING(p, FALSE).valid() ||
           CAM::IS_SCREEN_FADED_OUT() || CAM::IS_AIM_CAM_ACTIVE() || CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(FALSE, FALSE, FALSE);
}
}

// Where the camera stands, looks and how wide, handed to the game. It hangs on him, so the game moves it with him in every picture;
// ATTACH_CAM_TO_ENTITY is called once and the offset then written straight into the camera (gamemem.cpp: each further call would be a
// cut). FREE: that is not possible in this version of the game, the camera stands in the world and ROOT is his coming place.
void hand(const Ped& p, const Vector3& root, const Vector3& off, const Vector3& rot, float fov, float blurK, bool free) {
    static int hung = -1;  // the camera that hangs on him
    static Ped on{};
    if (hung >= 0 && !same(on, p)) hung = -1;  // (another figure: Flash and back)
    on = p;
    if (free) CAM::SET_CAM_COORD(g_cam, vec(root.x + off.x, root.y + off.y, root.z + off.z), FALSE), hung = -1;
    else if (hung != g_cam || (g_trial & 16) || !gamemem::camOffset(g_cam, off)) CAM::ATTACH_CAM_TO_ENTITY(g_cam, p, off, FALSE), hung = g_cam;  // world axes: it doesn't swing with Flash's heading
    CAM::SET_CAM_ROT(g_cam, rot, 2, FALSE);
    CAM::SET_CAM_FOV(g_cam, fov);
    CAM::SET_CAM_MOTION_BLUR_STRENGTH(g_cam, blurK);
}
// tests ("cammode BITS"): 16 hung up anew every tick as until 1.2.1 (a cut each), 32 free in the world, 256 no speed camera
void trial(int bits) { g_trial = bits, log("cammode: %d", bits); }

// Where he will stand in the picture that comes next. Until 1.2.1 the camera hung on him, with a new offset every tick: each such
// call is a cut to the game (2026-12-28), and at a cut it throws away what it has gathered over the last pictures. So at any speed
// every picture was drawn from nothing: far trees, signs and the road jagged and flickering ("180p"), while a car at the same pace
// looked fine. A camera set into the world without its switch for a cut is not one, but then nobody moves it with him: our tick
// comes before the game moves him, so the place has to be the coming one.
//   He rides on a carrier whose place is read evenly; his own is one picture late, and now and then (once a second) not: a jump of
// a whole step. So: the carrier, plus where he sits on it, plus the step it is about to make (its speed, for as long as the game's
// last steps really were).
struct Next {
    bool have = false, rode = false;
    Vector3 last{}, vel{}, rel{}, shown{}, err{};
    float step = 0.f;   // seconds the game moves things on by in a picture
    double t = 0;
} N;
Vector3 nextPlace(const Ped& p, float dt) {
    const double t = now();
    const Vector3 body = move::bodyAt(p);
    Vector3 c = body;
    const bool ride = move::carrierPos(c);
    // (off the carrier his own animation moves him: on by as much as last time)
    Vector3 v = ride ? move::carrierPush() : N.have && !N.rode && N.step > 0.0005f ? vec((c.x - N.last.x) / N.step, (c.y - N.last.y) / N.step, (c.z - N.last.z) / N.step) : vec(0, 0, 0);
    if (!ride && v.x * v.x + v.y * v.y + v.z * v.z > 40.f * 40.f) v = vec(0, 0, 0);
    const auto len = [](const Vector3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); };
    const bool fresh = !N.have || t - N.t > 0.25;
    if (fresh) N = Next{}, N.step = dt * move::worldScale(), N.rel = ride ? vec(body.x - c.x, body.y - c.y, body.z - c.z) : vec(0, 0, 0);
    else if (ride == N.rode) {
        const Vector3 d = vec(c.x - N.last.x, c.y - N.last.y, c.z - N.last.z);
        const float was = len(N.vel), went = len(d);
        // the game evens out its steps itself (a long frame lengthens the next ones by a tenth of it): the last one is the best guess
        if (was > 3.f && went > was * 0.002f && went < was * 0.06f) N.step = went / was;
        else N.step += (dt * move::worldScale() - N.step) * std::min(1.f, dt / 0.12f);
        if (ride) {
            // his seat on it, from whichever reading fits: against the carrier's last place, or (now and then) its present one
            const Vector3 a = vec(body.x - N.last.x, body.y - N.last.y, body.z - N.last.z), b = vec(body.x - c.x, body.y - c.y, body.z - c.z);
            const Vector3 r = a.x * a.x + a.y * a.y <= b.x * b.x + b.y * b.y ? a : b, e = vec(r.x - N.rel.x, r.y - N.rel.y, r.z - N.rel.z);
            const float k = len(e) > 1.5f ? 1.f : 1.f - std::exp(-dt / 0.10f);
            N.rel = vec(N.rel.x + e.x * k, N.rel.y + e.y * k, N.rel.z + e.z * k);
        }
    } else {  // on or off the carrier: the reading changes, the picture must not
        N.rel = ride ? vec(body.x - c.x, body.y - c.y, body.z - c.z) : vec(0, 0, 0);
    }
    Vector3 at = vec(c.x + N.rel.x + v.x * N.step, c.y + N.rel.y + v.y * N.step, c.z + N.rel.z + v.z * N.step);
    if (!fresh && ride != N.rode) {
        const Vector3 e = vec(N.shown.x + N.vel.x * N.step - at.x, N.shown.y + N.vel.y * N.step - at.y, N.shown.z + N.vel.z * N.step - at.z);
        N.err = len(e) < 3.f ? e : vec(0, 0, 0);
    }
    const float k = std::exp(-dt / 0.10f);
    N.err = vec(N.err.x * k, N.err.y * k, N.err.z * k);
    at = vec(at.x + N.err.x, at.y + N.err.y, at.z + N.err.z);
    N.last = c, N.vel = v, N.shown = at, N.rode = ride, N.have = true, N.t = t;
    return at;
}

struct Photo {
    float ang = 0, dist = 0, height = 0, fov = 50, ahead = 0, up = 0;
} g_photo;
bool g_fixed = false;
Vector3 g_fixedAt{};
void photo(float ang, float dist, float height, float fov, float ahead, float up) {
    release(false);
    g_fixed = false;
    g_photo = {ang, dist, height, fov, ahead, up};
}
void photoAt(float x, float y, float z, float ang, float dist, float height, float fov) {  // the same round a place, by the compass
    photo(ang, dist, height, fov, 0, 0);
    g_fixed = true, g_fixedAt = vec(x, y, z);
}
void photoTick(const Ped& p) {
    Vector3 at = g_fixed ? g_fixedAt : move::bodyAt(p);
    const float his = ENTITY::GET_ENTITY_HEADING(p);
    if (!g_fixed) at = vec(at.x - std::sin(his) * g_photo.ahead, at.y + std::cos(his) * g_photo.ahead, at.z + g_photo.up);
    const float h = (g_fixed ? 0.f : his) + g_photo.ang * kDeg;  // radians in this build
    const Vector3 off = vec(-std::sin(h) * g_photo.dist, std::cos(h) * g_photo.dist, g_photo.height);
    const float unit = camUnits() == 1 ? 1.f / kDeg : 1.f;
    const Vector3 rot = vec(-std::atan2(g_photo.height, g_photo.dist) * unit, 0, wrap180((h + 3.14159265f) / kDeg) * kDeg * unit);
    if (g_cam < 0) {
        g_cam = CAM::CREATE_CAMERA_WITH_PARAMS(kScriptedCamera, vec(at.x + off.x, at.y + off.y, at.z + off.z), rot, g_photo.fov, TRUE, 2);
        if (g_cam < 0) return;
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
    }
    const Vector3 me_ = ENTITY::GET_ENTITY_COORDS(p, FALSE);  // (it hangs on him: a fixed place is so and so far from him)
    hand(p, me_, vec(at.x + off.x - me_.x, at.y + off.y - me_.y, at.z + off.z - me_.z), rot, g_photo.fov, 0.f, false);
}

float g_yawS = 0;  // the eased yaw, in the game's units
bool g_yawHave = false;

// Never in a wall: from A, close by him, to where it wants to stand (O, from his middle). IS: how far off it is now; comes in at
// once and goes out again softly.
float g_groundRoom = 0;
void keepOut(const Ped& p, const Vector3& root, const Vector3& a, float& is, float dt, Vector3& o) {
    Vector3 way = vec(root.x + o.x - a.x, root.y + o.y - a.y, root.z + o.z - a.z);
    const float l = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
    if (l <= 0.2f) return;
    way = vec(way.x / l, way.y / l, way.z / l);
    float room = l;
    const collide::Face hit = collide::solid(a, way, l + 0.45f, p, move::carrier());
    if (hit.hit) room = std::max(0.6f, hit.dist - 0.45f);
    if (is <= 0.f || room < is) is = room;
    else is += (room - is) * (1.f - std::exp(-dt / 0.35f));
    const float r = std::min(is, l);
    o = vec(a.x + way.x * r - root.x, a.y + way.y * r - root.y, a.z + way.z * r - root.z);
}
// ---- on a wall. The view tips up along the front he runs up (and down along the one he runs down, past straight down: the
// wall is the floor then), the player's own turns come on top. Yaw, pitch and roll are eased on their own; the pitch may go
// past 90 degrees. Coming off, the view eases back to the game's camera, turned to where he runs.
Vector3 g_wallOut{};          // off the wall, eased
void wallView(const Ped& p, const Vector3& root, float gameYaw, float gamePitch, float groundPitch, float d, float dt, Vector3& rot, Vector3& off) {
    // everything here in degrees; gameYaw already carries the turn from the last wall (camYaw)
    const bool on = wall::on();
    if (on && !W.was) W.gy0 = gameYaw, W.gp0 = gamePitch;
    if (!on && W.was) W.offT = now();
    W.was = on;
    W.k += ((on ? 1.f : 0.f) - W.k) * (1.f - std::exp(-dt / (on ? 0.16f : 0.22f)));
    float wantY = gameYaw, wantP = groundPitch, wantR = 0;
    Vector3 out = vec(0, 0, 0);
    if (on) {
        wall::View v;
        wall::view(v);
        const float s = cfg.wallCam, dy = wrap180(gameYaw - W.gy0), dp = clampf(gamePitch - W.gp0, -60.f, 60.f);
        const float inY = dirHeading(-v.n.x, -v.n.y), outY = dirHeading(v.n.x, v.n.y);
        if (v.flip) wantY = outY + dy, wantP = -100.f + dp;
        else {
            const float z = v.d.z;
            // up: along the front to the sky; along it: the street far below comes into the picture; down: down at it
            wantP = (z > 0 ? lerpf(4.f, 55.f, z) : lerpf(4.f, -38.f, -z)) * s + dp;
            wantY = inY + dy - v.side * 54.f * s;
            wantR = v.side * 7.f * s;
            wantP = clampf(wantP, -80.f, 84.f);
        }
        out = v.n;
    }
    g_wallOut.x += (out.x - g_wallOut.x) * (1.f - std::exp(-dt / 0.15f));
    g_wallOut.y += (out.y - g_wallOut.y) * (1.f - std::exp(-dt / 0.15f));
    g_wallOut.z += (out.z - g_wallOut.z) * (1.f - std::exp(-dt / 0.15f));
    if (!W.have) W.yaw = gameYaw, W.pitch = groundPitch, W.roll = 0, W.have = true;
    const float k = 1.f - std::exp(-dt / 0.17f);
    W.yaw += wrap180(wantY - W.yaw) * k;
    W.pitch += (wantP - W.pitch) * k;
    W.roll += (wantR - W.roll) * k;
    d *= lerpf(1.f, 0.60f, W.k);  // closer than on the street: up there he was a small figure on a big front (pictures of 2026-12-25)
    const float y = W.yaw * kDeg, x = W.pitch * kDeg;
    const Vector3 f = vec(-std::sin(y) * std::cos(x), std::cos(y) * std::cos(x), std::sin(x));
    // the camera stands behind him along the view, a little further off the wall
    Vector3 o = vec(-f.x * d + g_wallOut.x * 0.9f, -f.y * d + g_wallOut.y * 0.9f, -f.z * d + g_wallOut.z * 0.9f + cfg.camHeight * g_kd * (1.f - W.k));
    // never in a wall: from half a metre off him to where it wants to stand
    const Vector3 a = vec(root.x + g_wallOut.x * 0.5f, root.y + g_wallOut.y * 0.5f, root.z + g_wallOut.z * 0.5f + 0.3f * (1.f - W.k));
    keepOut(p, root, a, W.dist, dt, o);
    off = o;
    // past straight down (or up) the same view has another heading and stands on its head
    float yy = W.yaw, pp = W.pitch, rr = W.roll;
    if (pp < -90.f) pp = -180.f - pp, yy += 180.f, rr += 180.f;
    else if (pp > 90.f) pp = 180.f - pp, yy += 180.f, rr += 180.f;
    const float unit = camUnits() == 1 ? 1.f : kDeg;
    rot = vec(pp * unit, wrap180(rr) * unit, wrap180(yy) * unit);
}
float wallTurn() { return W.was && W.have ? clampf(wrap180(camYaw() - W.gy0), -90.f, 90.f) : 0.f; }

// Turns the game's own camera to where the speed camera looks (after a jump off a wall, a corner), with the game's look
// control, as long as the player does not look round himself. What he sees does not change.
void unwind(bool he) {
    static float was = 0;
    static bool pushed = false;
    if (camTurn() == 0.f) return void(pushed = false);
    const float z = CAM::GET_GAMEPLAY_CAM_ROT(2).z, g = camUnits() == 1 ? z : z / kDeg;
    if (pushed) {
        const float left = camTurn() - wrap180(g - was);
        setCamTurn(std::fabs(left) < 0.5f || left * camTurn() < 0.f ? 0.f : left);
    }
    was = g, pushed = false;
    const float left = camTurn();
    if (left == 0.f) return log("camera: the game's camera looks the same way again");
    if (he || g_photo.dist > 0.f || wall::held()) return;
    PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, joaat("INPUT_LOOK_LR"), (left > 0 ? -1.f : 1.f) * std::min(1.f, 0.12f + std::fabs(left) * 0.03f));
    pushed = true;
}

void tick(bool on, float hs, float dt) {
    const Ped p = me();
    if (wall::on()) hs = std::max(hs, cfg.camDistFullKmh / 3.6f);  // the distance and the width of a fast run, however slow he is up there
    const float kmh = hs * 3.6f;
    if (g_photo.dist > 0.f && p.valid()) return photoTick(p);
    if (wall::held()) dt = 0.0001f;  // (a picture is being taken)
    float want = 0.f;
    // With sparse ticks (see prof.h) a camera we turn ourselves turns in steps, 15 times a second at 40 frames a second:
    // the picture stuttered though the frame rate was fine (user, 2026-12-20). Then the game's own camera stays.
    const bool smooth = !cfg.camOnlySmooth || prof::dense();
    if (smooth != g_smooth) {
        g_smooth = smooth;
        log("camera: our ticks run on %.0f %% of the frames: %s", prof::density() * 100, smooth ? "the speed camera may come on" : "the game's own camera stays");
    }
    if (on && smooth && !blocked(p)) want = clampf((kmh - cfg.camStartKmh) / std::max(1.f, cfg.camFullKmh - cfg.camStartKmh), 0.f, 1.f);
    want = want * want * (3.f - 2.f * want);  // smoothstep: soft at both ends
    // ease: up quickly, down a little slower, so a short dip doesn't pump the view
    const bool may = on && smooth && !blocked(p);
    const float rate = want > g_k ? cfg.camEase : cfg.camEase * 0.6f;
    // the field of view is held with the distance: narrowing it alone would look like the camera coming closer
    if (want > g_k || !may || g_dropAt < 0 || now() - g_dropAt >= cfg.camHold) g_k += (want - g_k) * std::min(1.f, dt * rate);
    {
        float wd = 0.f;
        if (may) wd = clampf((kmh - cfg.camStartKmh) / std::max(1.f, cfg.camDistFullKmh - cfg.camStartKmh), 0.f, 1.f);
        wd = wd * wd * (3.f - 2.f * wd);
        const double tn = now();
        if (wd >= g_kd - 0.01f) {
            g_dropAt = -1;
            g_kd += (wd - g_kd) * std::min(1.f, dt * cfg.camEase);
        } else {
            if (g_dropAt < 0) g_dropAt = tn;
            // held, then in slowly; at once only when the camera may not be on at all
            if (!may || tn - g_dropAt >= cfg.camHold) g_kd += (wd - g_kd) * std::min(1.f, dt * (may ? 1.2f : cfg.camEase));
        }
    }
    // off only after a moment at (almost) nothing, and on only for a clear effect: a speed dip or a bump made it switch
    // on and off within a frame or two (2026-12-20)
    const float kOn = std::max(g_k, g_kd);
    g_lowFor = kOn < 0.02f ? g_lowFor + dt : 0.f;
    if (g_cam >= 0 ? g_lowFor > 0.6f : kOn < 0.04f) {
        if (kOn < 0.02f) g_k = std::max(0.f, g_k), g_kd = std::max(0.f, g_kd);
        release(true);
        return;
    }
    if (const char* why = blockReason(p)) {
        if (g_cam >= 0) log("camera: blocked (%s)", why);
        release(false);
        g_k = g_kd = 0.f;
        return;
    }

    Vector3 rot = CAM::GET_GAMEPLAY_CAM_ROT(2);
    rot.z += camTurn() * (camUnits() == 1 ? 1.f : kDeg);  // (turned by a wall he came off: see camTurn)
    const float fov = CAM::GET_GAMEPLAY_CAM_FOV();
    if (!(fov > 5.f && fov < 150.f) || !std::isfinite(rot.x) || !std::isfinite(rot.z)) { release(false); return; }
    const bool free = !(g_trial & 16) && ((g_trial & 32) || !gamemem::camOffsetUsable());
    const Vector3 root = free ? nextPlace(p, dt) : move::bodyAt(p);
    if (g_cam < 0) {
        // the game's own distance, taken when we start (its camera is the one on screen then)
        const Vector3 gc = CAM::GET_GAMEPLAY_CAM_COORD();
        const float dx = gc.x - root.x, dy = gc.y - root.y, dz = gc.z - root.z;
        // The game's camera may be zoomed in at this moment (after running into something it was 2.7 m instead of
        // 3.9 m, log of 2026-12-20), and that was then kept for the whole run: never less than its usual distance.
        g_dist = clampf(std::sqrt(dx * dx + dy * dy + dz * dz), 3.9f, 8.f);
    }
    if (cfg.camPitchLimit) {
        // the game tips its camera by itself (down a slope, after a hit); at speed the view stays near level
        const float unit = camUnits() == 1 ? 1.f : kDeg;  // rot is in the game's units
        const float lo = lerpf(-89.f, cfg.camPitchMin, g_kd) * unit, hi = lerpf(89.f, cfg.camPitchMax, g_kd) * unit;
        rot.x = clampf(rot.x, lo, hi);
    }
    if (cfg.camTurnTime > 0.004f) {
        // the turning eased: the game's camera turns in small jolts when he slides along things
        const float full = (camUnits() == 1 ? 360.f : 360.f * kDeg);
        if (g_cam < 0 || !g_yawHave) g_yawS = rot.z, g_yawHave = true;
        float d = rot.z - g_yawS;
        while (d > full / 2) d -= full;
        while (d < -full / 2) d += full;
        g_yawS += d * (1.f - std::exp(-dt / cfg.camTurnTime));
        rot.z = g_yawS;
    } else g_yawHave = false;
    const float pitch = toRad(rot.x), yaw = toRad(rot.z);
    const float fx = -std::sin(yaw) * std::cos(pitch), fy = std::cos(yaw) * std::cos(pitch), fz = std::sin(pitch);
    const float d = g_dist + cfg.camPullBack * g_kd;
    float steady = 0.f;
    if (cfg.camSmoothHeight) {
        steady = smoothHeight(root.z, dt) - root.z;
        if (cfg.logSamples && now() >= g_nextShakeLog && g_shakeN > 100) {
            g_nextShakeLog = now() + 10.0;
            log("camera: height jerk a frame: Flash %.1f cm, the camera %.1f cm (%d frames)", g_shakeRaw / g_shakeN * 100, g_shakeCam / g_shakeN * 100, g_shakeN);
            g_shakeRaw = g_shakeCam = 0, g_shakeN = 0;
        }
    }
    Vector3 off = vec(-fx * d, -fy * d, -fz * d + cfg.camHeight * g_kd + steady);
    {
        const float s = slide::weight();
        off.z -= 0.30f * s * s * (3.f - 2.f * s) * g_kd;  // he is down on the ground: the picture goes down with him
    }
    const float ourFov = clampf(fov + cfg.camFovExtra * g_k, 5.f, 130.f);
    if (!(cfg.wallCam > 0.01f && (wall::on() || W.have))) {
        // (2026-12-25: on the ground too. It stood in a hotel's hall behind the glass while he ran along the street.)
        keepOut(p, root, vec(root.x, root.y, root.z + 0.55f), g_groundRoom, dt, off);
        W.dist = g_groundRoom;
    } else {
        g_groundRoom = W.dist;
        const float unit = camUnits() == 1 ? 1.f : 1.f / kDeg;
        if (!W.have) W.yaw = rot.z * unit, W.pitch = rot.x * unit, W.roll = 0, W.have = true, W.dist = W.dist > 0.f ? W.dist : d;
        const float gp = CAM::GET_GAMEPLAY_CAM_ROT(2).x * unit, wantYaw = rot.z * unit, wantPitch = rot.x * unit;
        const Vector3 plain = off;
        wallView(p, root, camYaw(), gp, wantPitch, d, dt, rot, off);
        // back at the ground's own view: that one goes on
        if (!wall::on() && W.k < 0.02f && std::fabs(wrap180(W.yaw - wantYaw)) < 1.f && std::fabs(W.pitch - wantPitch) < 1.f) W = WallView{}, off = plain;
    }
    if (g_cam < 0) {
        g_cam = CAM::CREATE_CAMERA_WITH_PARAMS(kScriptedCamera, vec(root.x + off.x, root.y + off.y, root.z + off.z), rot, fov, TRUE, 2);
        if (g_cam < 0 || !CAM::DOES_CAM_EXIST(g_cam)) {
            g_cam = -1;
            if (!g_logged) { g_logged = true; log("camera: could not create the speed camera"); }
            return;
        }
        CAM::RENDER_SCRIPT_CAMS(TRUE, TRUE, std::max(1, static_cast<int>(300 * move::worldScale())), TRUE, FALSE, 0);
        log("camera: speed camera on at %.0f km/h (game's distance %.1f m, fov %.0f)", kmh, g_dist, fov);
    }
    if (!free) {  // (in a slide the figure it hangs on may be down on the ground)
        float z, back;
        move::sunk(z, back);
        off.z -= z;
    }
    hand(p, root, off, rot, ourFov, blur() * g_k, free);
    move::setCamDebug(g_k, ourFov);
}

const char* cycle() {
    const int now = g_override >= 0 ? g_override : !cfg.camEnabled ? 2 : cfg.camBlur > 0.01f ? 1 : 0;
    g_override = (now + 1) % 3;
    static const char* const name[] = {"ON, without blur", "ON, with blur", "OFF (the game's camera)"};
    log("camera: Ctrl+F9: %s", name[g_override]);
    return name[g_override];
}
void resetOverride() { g_override = -1; }

bool rendering() { return g_cam >= 0 && CAM::DOES_CAM_EXIST(g_cam) && CAM::IS_CAM_RENDERING(g_cam); }
bool easingOut() { return now() < g_easeUntil; }

void onUnload() {
    release(false);
    g_k = g_kd = 0.f;
    g_dropAt = -1;
}
}
