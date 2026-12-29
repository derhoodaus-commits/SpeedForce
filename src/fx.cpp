// The effects: see fx.h.
#include "bind.h"
#include "lang.h"
#include "menu.h"
#include "fx.h"

#include <cmath>
#include <cstring>

#include "audio.h"
#include "common.h"
#include "attack.h"
#include "fist.h"
#include "hurt.h"
#include "gfx.h"
#include "tone.h"
#include "movement.h"
#include "phase.h"
#include "nav.h"
#include "prof.h"
#include "wall.h"
#include "slide.h"

namespace sf::fx {
namespace {
const char* const kBoneName[gfx::kBones] = {"SKEL_Head",   "SKEL_Neck1",  "SKEL_Spine3",    "SKEL_Pelvis",  "SKEL_L_UpperArm", "SKEL_L_Forearm",
                                            "SKEL_L_Hand", "SKEL_R_UpperArm", "SKEL_R_Forearm", "SKEL_R_Hand", "SKEL_L_Thigh",  "SKEL_L_Calf",
                                            "SKEL_L_Foot", "SKEL_R_Thigh", "SKEL_R_Calf",   "SKEL_R_Foot"};
// where an anchor is when its bone is not found: metres to the right, ahead and up from the hips
const float kFallback[gfx::kBones][3] = {{0, 0, 0.68f},      {0, 0, 0.55f},     {0, 0, 0.35f},      {0, 0, 0},         {-0.2f, 0, 0.45f}, {-0.26f, 0, 0.2f},
                                         {-0.28f, 0, -0.05f}, {0.2f, 0, 0.45f},  {0.26f, 0, 0.2f},   {0.28f, 0, -0.05f}, {-0.1f, 0, -0.1f}, {-0.1f, 0, -0.5f},
                                         {-0.1f, 0, -0.92f},  {0.1f, 0, -0.1f},  {0.1f, 0, -0.5f},   {0.1f, 0, -0.92f}};
constexpr uint32_t kCore = 0xC27BFEA1u;                   // joaat("core"): always loaded
constexpr uint64_t kLoopedOnBone = 0x4F8D9BFB6F7973B3ull;  // (fx, entity, bone, offset, rotation, scale, 4 x BOOL, int)
constexpr uint64_t kLoopedOnEntity = 0x5841BD5608DDAE5Full;

Ped g_ped;
bool g_fingers = false;
int g_bone[gfx::kBones];
int g_finger[2][5][3];
bool g_overlay = false, g_tried = false;
double g_last = 0, g_burstAt = -10, g_zapAt = -10, g_nextFlicker = 0, g_nextStats = 0;
float g_flick = 1.f, g_flickTo = 1.f, g_burstK = 0;
int g_sparks[2] = {0, 0}, g_body[2] = {0, 0};
bool g_sparkFailed = false;
gfx::Frame g_frame;
// the light of the lightning: each bolt lights its spot for a moment (0.9.0)
struct Glint {
    int bone = 0, col = 0;
    float off[3] = {};
    float size = 0;
    double born = -10;
    float life = 0.1f;
};
Glint g_glint[3];
int g_glintNext = 0;

void stopLooped(int& h) {
    if (h > 0) {
        if (GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST(h)) GRAPHICS::STOP_PARTICLE_FX_LOOPED(h, FALSE);
        h = 0;
    }
}
void stopParticles() {
    stopLooped(g_sparks[0]), stopLooped(g_sparks[1]), stopLooped(g_body[0]), stopLooped(g_body[1]);
}

int loopedOnBone(const char* name, Ped p, int bone, float scale) {
    if (g_sparkFailed || !STREAMING::HAS_NAMED_PTFX_ASSET_LOADED(kCore)) return 0;
    GRAPHICS::USE_PARTICLE_FX_ASSET(static_cast<int>(kCore));
    int h = bone > 0 && nativeExists(kLoopedOnBone)
                ? vh::invoke<int>(kLoopedOnBone, static_cast<int>(joaat(name)), p, bone, Vector3{}, Vector3{}, scale, FALSE, FALSE, FALSE, FALSE, 0)
                : 0;
    if (h <= 0 && nativeExists(kLoopedOnEntity)) {
        GRAPHICS::USE_PARTICLE_FX_ASSET(static_cast<int>(kCore));
        h = vh::invoke<int>(kLoopedOnEntity, static_cast<int>(joaat(name)), p, vec(0, 0, -0.9f), Vector3{}, scale, FALSE, FALSE, FALSE, FALSE, 0);
    }
    if (h <= 0) {
        g_sparkFailed = true;
        log("fx: the game's particle '%s' did not start: game particles off", name);
    }
    return h;
}

gfx::Options options() {
    gfx::Options o;
    o.bolts = cfg.fxOn && cfg.fxBolts;
    o.trails = cfg.fxOn && cfg.fxTrails;
    o.vignette = cfg.fxOn && cfg.fxVignette;
    o.flash = cfg.fxOn && cfg.flashEffect;
    o.hud = cfg.fxOn && cfg.hudOn;
    o.banners = cfg.fxOn && cfg.hudBanners;
    o.quality = cfg.fxQuality;
    o.boltAmount = cfg.fxBoltAmount;
    o.blueShare = cfg.fxBlue;
    o.boltWidth = cfg.fxBoltWidth, o.boltBright = cfg.fxBoltBright, o.boltGlow = cfg.fxBoltGlow;
    o.boltDepth = cfg.fxBoltDepth, o.boltBody = cfg.fxBoltBody;
    o.trailLength = cfg.fxTrailLength;
    o.trailWidth = cfg.fxTrailWidth;
    o.vibe = cfg.phaseFx, o.vibeStrength = cfg.phaseStrength, o.vibeShift = cfg.phaseShift;
    o.trailBright = cfg.fxTrailBright;
    o.slowTrail = cfg.spdTrail ? cfg.spdTrailStrength : 0.f;
    o.trailGlow = cfg.fxTrailGlow;
    o.vignetteStrength = cfg.fxVignetteStrength;
    o.tint = cfg.fxOn && cfg.fxTint;
    o.tintStrength = cfg.fxTintStrength;
    o.hudFelt = cfg.spdFeltSpeed;
    o.worldLook = cfg.fxOn && cfg.spdLook;
    o.worldLookStrength = cfg.spdLookStrength;
    o.afterimages = cfg.fxOn && cfg.spdAfter;
    o.afterStrength = cfg.spdAfterStrength;
    o.navDistance = cfg.navDistance;
    o.marker = cfg.fistMarker;
    wcsncpy_s(o.fistKeys, menu::buttonsOf(bind::Fist).c_str(), _TRUNCATE);
    o.attacks = cfg.atkFx;
    o.attackBolts = cfg.atkBolts;
    o.ghosts = cfg.atkGhosts, o.air = cfg.atkAir && cfg.atkAirStrength > 0.01f, o.dust = cfg.atkDust, o.airStrength = cfg.atkAirStrength;
    o.spray = cfg.fxOn && cfg.waterSpray;
    o.sprayAmount = cfg.waterSprayAmount;
    o.test = cfg.test;
    o.hudX = cfg.hudX, o.hudY = cfg.hudY, o.hudScale = cfg.hudScale, o.bannerY = cfg.hudBannerY;
    o.pipX = cfg.statusX, o.pipY = cfg.statusY;
    return o;
}

// the camera the picture was drawn with, as three axes
int g_synced = 0;  // ticks in which the camera was moved on to match the body
int g_syncLog = 0;  // tests: so many ticks are written down
struct Guess { double n = 0, a = 0, s = 0, z = 0; };  // tests: how far a guess of the camera's next place was off (along, aside, up)
Guess g_guess[3];
float g_camLast[3] = {}, g_camStep[3] = {}, g_foot[3] = {};
bool g_camHave = false, g_footHave = false;
bool camera(gfx::Frame& f) {
    const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD();
    Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    float fov = CAM::GET_FINAL_RENDERED_CAM_FOV();
    if (camUnits() == 1 || std::fabs(r.x) > 3.2f || std::fabs(r.z) > 6.4f) r.x *= kDeg, r.y *= kDeg, r.z *= kDeg;  // degrees after all
    if (fov > 3.5f) fov *= kDeg;
    if (fov < 0.15f || fov > 2.6f) return false;
    const float sp = std::sin(r.x), cp = std::cos(r.x), sy = std::sin(r.z), cy = std::cos(r.z);
    f.cam[0] = c.x, f.cam[1] = c.y, f.cam[2] = c.z;
    f.fwd[0] = -sy * cp, f.fwd[1] = cy * cp, f.fwd[2] = sp;
    f.right[0] = cy, f.right[1] = sy, f.right[2] = 0;
    f.up[0] = sy * sp, f.up[1] = -cy * sp, f.up[2] = cp;
    if (std::fabs(r.y) > 0.002f && std::isfinite(r.y)) {  // the camera on a wall rolls
        const float cr = std::cos(r.y), sr = std::sin(r.y);
        for (int i = 0; i < 3; i++) {
            const float a = f.right[i], b = f.up[i];
            f.right[i] = a * cr - b * sr, f.up[i] = b * cr + a * sr;
        }
    }
    f.tanHalfFov = std::tan(fov * 0.5f);
    return true;
}

void bones(Ped p, gfx::Frame& f, bool fingersToo) {
    prof::Scope timed(prof::pBones);
    if (memcmp(&p, &g_ped, sizeof(Ped)) != 0) {
        g_ped = p;
        int found = 0;
        for (int i = 0; i < gfx::kBones; i++) {
            g_bone[i] = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat(kBoneName[i])));
            if (g_bone[i] > 0) found++;
        }
        int joints = 0;
        for (int h = 0; h < 2; h++)
            for (int i = 0; i < 5; i++)
                for (int j = 0; j < 3; j++) {
                    char n[32];
                    snprintf(n, sizeof n, "SKEL_%c_Finger%d%d", h ? 'R' : 'L', i, j);
                    g_finger[h][i][j] = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat(n)));
                    if (g_finger[h][i][j] > 0) joints++;
                }
        g_fingers = joints == 30;
        stopParticles();
        log("fx: %d of %d anchor bones found, %d of 30 joints of his fingers", found, gfx::kBones, joints);
    }
    const Vector3 at = move::bodyAt(p);
    const float h = ENTITY::GET_ENTITY_HEADING(p);  // radians in this build
    const float s = std::sin(h), c = std::cos(h);
    // the hips as the skeleton has them (the entity's own position is a frame ahead of the drawn body at speed)
    Vector3 hip = at;
    if (g_bone[gfx::bPelvis] > 0) hip = attack::seen("SKEL_Pelvis", ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, g_bone[gfx::bPelvis]));
    for (int i = 0; i < gfx::kBones; i++) {
        Vector3 b;
        if (g_bone[i] > 0) {
            b = attack::seen(kBoneName[i], ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, g_bone[i]));
        } else {
            const float* k = kFallback[i];
            b = vec(hip.x + k[0] * c - k[1] * s, hip.y + k[0] * s + k[1] * c, hip.z + k[2]);
        }
        f.bone[i][0] = b.x, f.bone[i][1] = b.y, f.bone[i][2] = b.z;
    }
    f.haveFingers = g_fingers && fingersToo;
    if (f.haveFingers)
        for (int h2 = 0; h2 < 2; h2++) {
            // (the fingers go with the hand: while an attack leans his figure, that one is not where the game says)
            const int hand = h2 ? gfx::bRHand : gfx::bLHand;
            const Vector3 g = g_bone[hand] > 0 ? ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, g_bone[hand]) : vec(f.bone[hand][0], f.bone[hand][1], f.bone[hand][2]);
            const float ox = f.bone[hand][0] - g.x, oy = f.bone[hand][1] - g.y, oz = f.bone[hand][2] - g.z;
            for (int i = 0; i < 5; i++)
                for (int j = 0; j < 3; j++) {
                    Vector3 b = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, g_finger[h2][i][j]);
                    b.x += ox, b.y += oy, b.z += oz;
                    f.finger[h2][i][j][0] = b.x, f.finger[h2][i][j][1] = b.y, f.finger[h2][i][j][2] = b.z;
                }
        }
}
}  // namespace

bool overlay() { return g_overlay; }
void syncLog(int ticks) { g_syncLog = ticks; }
const gfx::Frame& lastFrame() { return g_frame; }

void applyConfig() {
    tone::set(tone::kBolts, cfg.fxColor, cfg.fxRgb);
    {
        const float h = CLOCK::GET_CLOCK_HOURS() + CLOCK::GET_CLOCK_MINUTES() / 60.f, dusk = (h - 18.5f) / 1.5f, dawn = (7.f - h) / 1.5f;
        tone::night(std::min(1.f, std::max(0.f, std::max(dusk, dawn))));
    }
    tone::set(tone::kTrail, cfg.fxTrailColor < 0 ? cfg.fxColor : cfg.fxTrailColor, cfg.fxTrailColor < 0 ? cfg.fxRgb : cfg.fxTrailRgb);
    gfx::setOptions(options());
    // the settings menu is drawn by the overlay too: it runs for the menu even with every effect off
    const bool wantOverlay = cfg.fxOverlay && (cfg.fxOn || cfg.menuOn);
    if (wantOverlay && !g_tried) {
        g_tried = true;
        g_overlay = gfx::start();
    } else if (!wantOverlay && g_tried) {
        gfx::stop();
        g_tried = false;
        g_overlay = false;
    }
    if (!cfg.fxOn || !cfg.fxSparks) stopLooped(g_sparks[0]), stopLooped(g_sparks[1]);
    if (!cfg.fxOn || !cfg.fxBodyParticles) stopLooped(g_body[0]), stopLooped(g_body[1]);
}
void init() { applyConfig(); }

void tick(double t, float charge) {
    const float dt = static_cast<float>(std::min(0.1, std::max(0.001, t - g_last)));
    g_last = t;
    g_overlay = gfx::running();
    const Ped p = me();
    const bool on = move::active();
    gfx::Frame f;
    f.t = t;
    f.on = on;
    f.charge = charge;
    f.hurt = hurt::amount(f.hurtDir);
    f.show = on || charge > 0.f || f.hurt > 0.01f;

    // against the world: in the speedster's slowed world 300 km/h are 600 to everything around him
    f.slow = on ? clampf(speedster::scale(), 0.02f, 1.f) : 1.f;
    f.speedster = on ? speedster::mode() : 0;
    // the cool look belongs to the crawl from standing; with the running one a little of it
    f.cool = f.speedster ? clampf((1.f - f.slow) * (f.speedster == speedster::Stand ? 1.25f : 0.5f), 0.f, 1.f) : 0.f;
    f.ownTime = on && (speedster::animFactor() > 1.01f || (f.speedster && speedster::byClock()));
    f.water = move::onWater() ? 1.f - move::waterSink() : 0.f;
    f.waterZ = move::waterZ();
    {
        const float h = CLOCK::GET_CLOCK_HOURS() + CLOCK::GET_CLOCK_MINUTES() / 60.f;
        const float up = clampf((h - 5.6f) / 1.6f, 0.f, 1.f), down = clampf((20.6f - h) / 1.6f, 0.f, 1.f);
        const float d = std::min(up, down);
        f.day = d * d * (3.f - 2.f * d);
    }
    f.phase = on ? phase::amount() : 0.f, f.phaseIn = phase::inside(), f.phaseThrough = phase::through();
    {
        phase::Leaf d;
        if (f.phase > 0.f && phase::door(d)) {
            f.haveDoor = true, f.doorW = d.w, f.doorH = d.h, f.doorHalf = d.half;
            f.doorAt[0] = d.at.x, f.doorAt[1] = d.at.y, f.doorAt[2] = d.at.z, f.doorN[0] = d.n.x, f.doorN[1] = d.n.y, f.doorN[2] = d.n.z;
            f.doorX[0] = d.x.x, f.doorX[1] = d.x.y, f.doorX[2] = d.x.z;
        }
    }
    audio::water(f.water);
    {
        f.fist = fist::selected() && on, f.wheel = fist::wheelOpen(), f.wheelFist = fist::wheelOnFist(), f.fistGlow = fist::glow();
        fist::Target g;
        if (fist::target(g)) f.target = true, f.targetCar = g.car, f.targetDist = g.dist, f.targetAt[0] = g.at.x, f.targetAt[1] = g.at.y, f.targetAt[2] = g.at.z;
    }
    attack::frame(f);
    const bool own = f.speedster && speedster::byClock();  // a person's pace, shown as it is
    f.kmh = on ? move::speed() * 3.6f / (own ? 1.f : f.slow) : 0.f;
    f.limitKmh = move::limitOf(move::level()) / f.slow;
    if (f.speedster == speedster::Stand) f.limitKmh = own ? (move::handsOff() ? 30.f : move::limitOf(move::level())) : cfg.spdSprintKmh / f.slow;
    f.level = move::level(), f.boost = move::boost();
    f.fx = move::intensity();
    if (p.valid()) {  // the way to the waypoint
        const Vector3 at = move::bodyAt(p);
        nav::guideTick(on, t, at);
        const nav::Guide& g = nav::guide();
        if (g.active) f.nav = true, f.navDist = g.road > 0 ? g.road : g.dist;  // by road, as the crow flies without one
    }
    const bool body = cfg.fxOn && f.show && p.valid();
    if (body) {
        f.haveCam = camera(f);
        bones(p, f, phase::amount() > 0.01f || attack::busy());
        // The camera read here is the last picture's, always. His body is read as of the last
        // picture in some ticks and as of this one in others (under 35 pictures a second, in about every other tick):
        // then the bolts and streaks were drawn a whole step (2 to 5 m at speed) off his body, every other picture.
        // When the body is read as of this tick, the camera is moved on by the same step.
        if (cfg.fxSync && f.haveCam) {
            Vector3 cn, cb;
            // In the slowed world the mod itself puts the carrier a step on in this very tick, and the body read here is there
            // already in most ticks: measured at 310 km/h, 3.5 m ahead of the picture, so the trail sat in front of him.
            if (move::carrierSet(cn, cb) || move::carrierMoved(cn, cb)) {
                const Vector3 at = move::bodyAt(p);
                const float sx = cn.x - cb.x, sy = cn.y - cb.y, sz = cn.z - cb.z;
                float dn = (at.x - cn.x) * (at.x - cn.x) + (at.y - cn.y) * (at.y - cn.y);
                float db = (at.x - cb.x) * (at.x - cb.x) + (at.y - cb.y) * (at.y - cb.y);
                float step = sx * sx + sy * sy;
                if (wall::on()) {  // his hips are off the carrier along the wall there: compared by the way along the step
                    step += sz * sz;
                    const float a = (at.x - cb.x) * sx + (at.y - cb.y) * sy + (at.z - cb.z) * sz;
                    dn = step > 0.01f ? std::fabs(a / step - 1.f) : 1.f, db = step > 0.01f ? std::fabs(a / step) : 0.f;
                }
                if (step > 0.09f && dn < db) {
                    f.cam[0] += sx, f.cam[1] += sy, f.cam[2] += sz;
                    g_synced++;
                }
            }
        }
        if (g_syncLog > 0) {
            const Vector3 c0 = CAM::GET_FINAL_RENDERED_CAM_COORD();
            const float cam[3] = {c0.x, c0.y, c0.z};
            float own[3];
            for (int i = 0; i < 3; i++) own[i] = cam[i] - g_camLast[i];
            if (g_camHave && g_footHave) {  // what was guessed in the last tick, against what it became: his step, its own last step, both
                const float l = std::sqrt(g_foot[0] * g_foot[0] + g_foot[1] * g_foot[1]);
                if (l > 0.3f) {
                    const float dx = g_foot[0] / l, dy = g_foot[1] / l;
                    const float bs = -g_camStep[0] * dy + g_camStep[1] * dx;
                    const float ga[3] = {l, g_camStep[0] * dx + g_camStep[1] * dy, l}, gs[3] = {0, bs, bs}, gz[3] = {g_foot[2], g_camStep[2], g_camStep[2]};
                    for (int k = 0; k < 3; k++) {
                        const double ea = own[0] * dx + own[1] * dy - ga[k], es = -own[0] * dy + own[1] * dx - gs[k], ez = own[2] - gz[k];
                        g_guess[k].n++, g_guess[k].a += ea * ea, g_guess[k].s += es * es, g_guess[k].z += ez * ez;
                    }
                }
            }
            Vector3 cn0, cb0;
            g_footHave = move::carrierSet(cn0, cb0);
            if (g_footHave) g_foot[0] = cn0.x - cb0.x, g_foot[1] = cn0.y - cb0.y, g_foot[2] = cn0.z - cb0.z;
            for (int i = 0; i < 3; i++) g_camStep[i] = g_camHave ? own[i] : 0.f, g_camLast[i] = cam[i];
            g_camHave = true;
            if (g_syncLog == 1)
                for (int k = 0; k < 3; k++) {
                    const double n = std::max(1.0, g_guess[k].n);
                    log("sync: guess by %s: off by %.2f m along, %.2f aside, %.2f up (%.0f ticks)", k == 0 ? "his step" : k == 1 ? "its own last step" : "his step along, its own else",
                        std::sqrt(g_guess[k].a / n), std::sqrt(g_guess[k].s / n), std::sqrt(g_guess[k].z / n), g_guess[k].n);
                    g_guess[k] = Guess(), g_camHave = false, g_footHave = false;
                }
            g_syncLog--;
            Vector3 cn, cb;
            const bool set = move::carrierSet(cn, cb), moved = !set && move::carrierMoved(cn, cb);
            const float sx = cn.x - cb.x, sy = cn.y - cb.y, l = std::sqrt(sx * sx + sy * sy);
            const Vector3 at = move::bodyAt(p), c = CAM::GET_FINAL_RENDERED_CAM_COORD(), veh = ENTITY::GET_ENTITY_COORDS(move::carrier(), FALSE);
            const float dx = l > 0.01f ? sx / l : 0.f, dy = l > 0.01f ? sy / l : 0.f;
            const auto along = [&](float x, float y) { return (x - cb.x) * dx + (y - cb.y) * dy; };
            log("sync: %s step %.2f m | carrier %.2f, he %.2f, his hips %.2f, chest %.2f, the camera %.2f, drawn with %.2f", set ? "set" : moved ? "moved" : "-", l, along(veh.x, veh.y),
                along(at.x, at.y), along(f.bone[gfx::bPelvis][0], f.bone[gfx::bPelvis][1]), along(f.bone[gfx::bChest][0], f.bone[gfx::bChest][1]), along(c.x, c.y), along(f.cam[0], f.cam[1]));
        }
        f.haveBones = true;
        attack::arms(f);
    }
    g_frame = f;
    if (wall::held()) f.held = true;  // (tests: a picture is taken)
    f.slide = 0.f;
    if (on && slide::sparks(f.wallP, f.wallV)) {
        f.slide = 1.f, f.wallN[0] = f.wallN[1] = 0.f, f.wallN[2] = 1.f;
        f.dust = 0.7f, f.ground = f.wallP[2];
    }
    if (cfg.wallSparks && wall::on() && on) {
        wall::View w;
        wall::view(w);
        f.wall = 1.f;
        f.wallP[0] = w.p.x, f.wallP[1] = w.p.y, f.wallP[2] = w.p.z, f.wallN[0] = w.n.x, f.wallN[1] = w.n.y, f.wallN[2] = w.n.z;
        f.wallV[0] = w.d.x * w.v, f.wallV[1] = w.d.y * w.v, f.wallV[2] = w.d.z * w.v;
        if (cfg.logSamples && f.haveBones) {  // how often a foot is near enough to throw sparks (tests)
            static int ticks = 0, hit = 0;
            static float lo = 9, hi = -9;
            float best = 9;
            for (int b : {gfx::bLFoot, gfx::bRFoot}) {
                const float o = (f.bone[b][0] - w.p.x) * w.n.x + (f.bone[b][1] - w.p.y) * w.n.y + (f.bone[b][2] - w.p.z) * w.n.z;
                best = std::min(best, o);
            }
            lo = std::min(lo, best), hi = std::max(hi, best);
            ticks++, hit += best < 0.24f;
            if (ticks >= 60) log("fx: on the wall: a foot throws sparks in %d of %d ticks, the lower ankle %.2f to %.2f m off it", hit, ticks, lo, hi), ticks = hit = 0, lo = 9, hi = -9;
        }
    }
    if (g_overlay) gfx::publish(f);
    const int zaps = g_overlay ? gfx::takeZaps() : 0;
    if (zaps > 0 && body && t - g_zapAt > 0.12) {
        g_zapAt = t;
        audio::zap(std::max(f.fx, charge));
    }
    audio::tick(on, f.kmh, f.limitKmh, std::max(on ? f.fx : 0.f, charge), dt);
    if (!body) {
        stopParticles();
        return;
    }
    const float I = std::max(on ? f.fx : 0.f, charge);
    // ---- light: the charge on the body lights the ground and the walls around it. A light drawn by a script lasts one
    // frame, so on frames without a tick of ours it is missing: when ticks are missed, it is kept faint.
    if (cfg.fxLights) {
        if (t >= g_nextFlicker) {
            g_nextFlicker = t + 0.05 + 0.05 * (std::rand() % 100) / 100.0;
            g_flickTo = 0.7f + 0.6f * (std::rand() % 100) / 100.f;
        }
        g_flick += (g_flickTo - g_flick) * std::min(1.f, dt * 14.f);  // eased: a shimmer, not a strobe
        const move::Debug& d = move::debug();
        const float cover = d.frames > 0 ? std::min(1.f, static_cast<float>(d.ticks) / d.frames) : 1.f;
        // a light lasts one frame: with sparse ticks it was there on four frames of ten, a strobe (2026-12-20)
        const float steady = cover > 0.92f && prof::dense() ? 1.f : 0.f;
        // This was one lamp at the chest, always on: in the dark all of Flash glowed while he stood, lit from below
        // (user, 2026-12-20). Now the light is the lightning's: each bolt lights its own spot for a moment (below),
        // and of the steady light only light_base stays (0 by default).
        float power = (55.f + 170.f * I) * g_flick * steady * cfg.fxLightBase;
        float range = 3.5f + 3.5f * I;
        const float ba = static_cast<float>(t - g_burstAt);
        if (ba >= 0 && ba < 0.45f) {
            const float k = (1.f - ba / 0.45f) * (1.f - ba / 0.45f) * g_burstK;
            power += 800.f * k;
            range += 9.f * k;
        }
        // dark lightning throws no light (and a lamp of the colour black shines pale yellow in this game)
        const float shine = 1.f - tone::dark(tone::kBolts);
        power *= cfg.fxLightStrength * shine;
        const float* c = f.bone[gfx::bChest];
        if (power > 1.f && prof::dense()) {
            int r = 255, g = 150, b = 40;
            tone::light(r, g, b);
            GRAPHICS::DRAW_LIGHT_WITH_RANGE(vec(c[0], c[1], c[2] + 0.1f), r, g, b, range, power);
        }
        // ---- the bolts' own light: short, small, where the bolt is
        gfx::Spark sp[4];
        const int n = g_overlay ? gfx::takeSparks(sp, 4) : 0;
        for (int i = 0; i < n; i++) {
            // the big ones always, of the small ones about every other: three lights at most at a time
            if (sp[i].size < 0.5f && (std::rand() & 1)) continue;
            Glint& g = g_glint[g_glintNext++ % 3];
            if (t - g.born < g.life * 0.5f && g.size > sp[i].size) continue;  // a bigger one still shines there
            g.bone = sp[i].bone, g.col = sp[i].col, g.size = sp[i].size;
            memcpy(g.off, sp[i].off, sizeof(g.off));
            g.born = t;
            g.life = 0.07f + 0.07f * sp[i].size;
        }
        if (steady > 0.f)
            for (const Glint& g : g_glint) {
                const float a = static_cast<float>(t - g.born) / g.life;
                if (a < 0.f || a >= 1.f) continue;
                const float k = (1.f - a) * (1.f - a);
                const float pw = (2.2f + 7.f * g.size) * (0.6f + 0.6f * I) * k * cfg.fxLightStrength * shine;
                const float rg = 1.1f + 1.7f * g.size;
                const float* b = f.bone[g.bone];
                if (pw > 1.f) {
                    int r = g.col == 2 ? 150 : 255, gr = g.col == 2 ? 190 : g.col == 1 ? 190 : 140, bl = g.col == 2 ? 255 : 40;
                    tone::light(r, gr, bl);
                    GRAPHICS::DRAW_LIGHT_WITH_RANGE(vec(b[0] + g.off[0], b[1] + g.off[1], b[2] + g.off[2]), r, gr, bl, rg, pw);
                }
            }
    }
    if (cfg.fxLights && cfg.atkFx) attack::lights(f, t);
    // ---- the game's own sparks at the feet while running fast (orange by themselves)
    const bool wallRun = cfg.wallSparks && wall::on() && f.kmh > 25.f && !g_overlay;  // (up a wall: the player wants them there, and only there)
    const bool wantSparks = on && move::riding() && (wallRun || (cfg.fxSparks && f.kmh > 90.f));
    if (wantSparks && !g_sparkFailed) {
        const float scale = (0.5f + 0.7f * I) * (cfg.fxQuality >= 2 ? 1.f : 0.7f);
        for (int i = 0; i < (cfg.fxQuality >= 2 ? 2 : 1); i++) {
            if (g_sparks[i] <= 0 || !GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST(g_sparks[i]))
                g_sparks[i] = loopedOnBone("ent_amb_scrape_sparks_loop", p, g_bone[i ? gfx::bRFoot : gfx::bLFoot], scale);
            float r = 1.0f, g = 0.62f, b = 0.20f;
            tone::warm(r, g, b);
            if (g_sparks[i] > 0 && b >= 0.25f) GRAPHICS::SET_PARTICLE_FX_LOOPED_COLOUR(g_sparks[i], r, g, b, FALSE);  // (orange by themselves)
        }
    } else {
        stopLooped(g_sparks[0]), stopLooped(g_sparks[1]);
    }
    // ---- optional: the game's electric crackle on the body, tinted orange
    if (cfg.fxBodyParticles && !g_sparkFailed) {
        for (int i = 0; i < 2; i++) {
            if (g_body[i] <= 0 || !GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST(g_body[i])) {
                g_body[i] = loopedOnBone("ent_amb_electric_crackle", p, g_bone[i ? gfx::bPelvis : gfx::bChest], 0.35f + 0.3f * I);
                float r = 1.0f, g = 0.55f, b = 0.08f;
                tone::warm(r, g, b);
                if (g_body[i] > 0) GRAPHICS::SET_PARTICLE_FX_LOOPED_COLOUR(g_body[i], r, g, b, FALSE);
            }
        }
    } else {
        stopLooped(g_body[0]), stopLooped(g_body[1]);
    }
    if (cfg.logSamples && t >= g_nextStats) {
        g_nextStats = t + 10.0;
        char s[200];
        gfx::stats(s, sizeof(s));
        log("fx: %s; sparks %d %d", s, g_sparks[0], g_sparks[1]);
    }
}

void onTransform(bool on) {
    const double t = now();
    if (cfg.fxOn) {
        g_burstAt = t;
        g_burstK = on ? 1.f : 0.6f;
        gfx::flash(on ? 1.f : 0.7f, on ? 1 : 0);
        gfx::burst(on ? 1.f : 0.5f);
        gfx::pulse(on ? 1.f : 0.5f);
        if (cfg.fxShake) CAM::SHAKE_GAMEPLAY_CAM(static_cast<int>(joaat("JOLT_SHAKE")), on ? 0.9f : 0.5f);
    }
    wchar_t sub[96];
    if (move::level() < 1) swprintf(sub, 96, L"%ls  \u00B7  %.0f km/h", TR("hud.everyday", "EVERYDAY"), move::limitOf(0));
    else {
        wchar_t lv[48];
        swprintf(lv, 48, TR("hud.level", "LEVEL %d"), move::level());
        swprintf(sub, 96, L"%ls  \u00B7  %.0f km/h", lv, move::limitOf(move::level()));
    }
    gfx::banner(on ? TR("banner.on", "S P E E D F O R C E   O N") : TR("banner.off", "S P E E D F O R C E   O F F"), on ? sub : L"", 2.4, on);
    audio::transform(on);
}

void onLevel(int level) {
    if (cfg.fxOn && cfg.fxLevelPulse) {
        gfx::pulse(0.45f + 0.2f * level);
        gfx::flash(0.22f + 0.09f * level, 0);
        gfx::burst(0.2f + 0.25f * level);
        g_burstAt = now();
        g_burstK = 0.15f + 0.15f * level;
    }
    wchar_t text[64], sub[96];
    if (level < 1) wcsncpy_s(text, TR("banner.everyday", "E V E R Y D A Y"), _TRUNCATE);
    else swprintf(text, 64, TR("banner.level", "L E V E L   %d"), level);
    swprintf(sub, 96, TR("banner.up_to", "up to %.0f km/h"), move::limitOf(level));
    gfx::banner(text, sub, 1.7, true);
    audio::level(level);
}

void onCombo(int count, int of) { gfx::combo(count, of, 1.6); }

void check() {
    const gfx::Frame& f = g_frame;
    char s[200];
    gfx::stats(s, sizeof(s));
    log("fx check: %s", s);
    if (!f.haveCam || !f.haveBones) return log("fx check: no camera or bones (speed mode off?)");
    alignas(16) float sx[4] = {}, sy[4] = {};
    for (int i : {gfx::bHead, gfx::bPelvis, gfx::bLFoot, gfx::bRHand}) {
        const float* b = f.bone[i];
        const float d[3] = {b[0] - f.cam[0], b[1] - f.cam[1], b[2] - f.cam[2]};
        const float z = d[0] * f.fwd[0] + d[1] * f.fwd[1] + d[2] * f.fwd[2];
        const float x = (d[0] * f.right[0] + d[1] * f.right[1] + d[2] * f.right[2]) / z / f.tanHalfFov;
        const float y = (d[0] * f.up[0] + d[1] * f.up[1] + d[2] * f.up[2]) / z / f.tanHalfFov;
        const BOOL on = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(vec(b[0], b[1], b[2]), reinterpret_cast<Any>(sx), reinterpret_cast<Any>(sy));
        // ours: -1..1 across the height, x in units of half the height; the game's: 0..1 across the screen
        log("fx check: %s: ours x %.3f y %.3f (z %.2f m); the game says %d: %.3f %.3f -> as ours x*aspect %.3f y %.3f", kBoneName[i], x, -y, z, on, sx[0], sy[0],
            (sx[0] - 0.5f) * 2.f, (sy[0] - 0.5f) * 2.f);
    }
    log("fx check: tan(fov/2) %.3f, camera %.1f %.1f %.1f, forward %.2f %.2f %.2f", f.tanHalfFov, f.cam[0], f.cam[1], f.cam[2], f.fwd[0], f.fwd[1], f.fwd[2]);
}

void onUnload() {
    stopParticles();
    gfx::stop();
    g_overlay = false;
}
}  // namespace sf::fx
