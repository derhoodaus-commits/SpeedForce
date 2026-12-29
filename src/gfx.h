// SpeedForce's own drawing layer (Phases 5 and 7).
//
// The game build has no drawing natives for scripts (no lines, no polygons), and ViceHook's overlay draws only
// upright rectangles, text and images, repainted on the CPU. So SpeedForce brings its own: a click-through window over
// the game, drawn with Direct2D on the GPU by its own thread. The script tick only publishes what there is to show
// (camera, bone positions, speed, level); the thread projects and draws it: the bolts on the body, the trails, the
// pulsing screen edge, the flashes, and the HUD.
#pragma once
#include <cstdint>

namespace sf::gfx {

constexpr int kBones = 16;
// the anchors, in this order (see fx.cpp for the bone names)
enum { bHead, bNeck, bChest, bPelvis, bLArm, bLFore, bLHand, bRArm, bRFore, bRHand, bLThigh, bLCalf, bLFoot, bRThigh, bRCalf, bRFoot };

struct Frame {
    double t = 0;           // now() of the tick
    bool show = false;      // anything to show at all (speed mode on, charging, or an event running)
    bool on = false;        // the speed mode is on
    bool haveCam = false, haveBones = false;
    float cam[3] = {}, fwd[3] = {}, right[3] = {}, up[3] = {};
    float tanHalfFov = 0.47f;  // of the vertical field of view
    float bone[kBones][3] = {};
    bool haveFingers = false;         // while he vibrates or attacks: left and right, thumb to little finger, three joints each
    float finger[2][5][3][3] = {};
    float kmh = 0, limitKmh = 200;
    int level = 1;          // 0: the everyday mode
    int boost = 0;          // the R2 boost: 1 he walks, 2 he runs
    float fx = 0;           // 0..1: the level's effect strength (eased)
    float charge = 0;       // 0..1: the charge-up before a change from standing
    float slow = 1.f;       // the speedster: the world's time scale (1 = normal). KMH and LIMITKMH are against the slowed world
    int speedster = 0;      // 0 off, 1 running, 2 the walking pace
    float cool = 0;         // 0..1: the slow world's look (cooler, darker at the edge; he stays warm)
    bool ownTime = false;   // the speedster: his animation runs in real time
    float water = 0;        // 0..1: he runs on water (1 on the surface, less while sinking in)
    float waterZ = 0;       // the water's surface under him
    float day = 1.f;        // 0 night .. 1 day: how bright the spray is
    bool nav = false;       // a destination is set on the map, and how far it is
    float navDist = 0;
    float phase = 0, phaseIn = 0, phaseThrough = 0;  // phasing: he vibrates; how deep in a door he is; 1 the moment he is through, fading
    bool haveDoor = false;  // that door: its middle, the way through it, its size, and where he went through
    float doorAt[3] = {}, doorN[3] = {}, doorX[3] = {}, doorW = 1, doorH = 2, doorHalf = 0.03f;
    bool debugOn = false;
    // the lightning fist: chosen, the wheel is open, the wheel is on the bare hands, 1 the moment it is switched
    bool fist = false, wheel = false, wheelFist = false;
    float fistGlow = 0;
    bool target = false, targetCar = false;  // what it is locked on: its middle, how far
    float targetAt[3] = {}, targetDist = 0;
    // an attack: the charge at his hands, 1 while his right hand vibrates, the ghosts of his fists, where he faces
    bool attack = false;
    float handL = 0, handR = 0, handVibe = 0, ghosts = 0, face[2] = {0, 1};
    bool held = false;  // tests: he stands still for a picture
    float gather = 0, swingL = 0, swingR = 0;  // the throw charges in his right hand; a fist strikes (its trail)
    // what his speed does to the air (air.cpp): balls of bent light about his fists (how strong, their radius in metres),
    // dust about his feet, the ground's height there, 1 while the last blow stands still
    float ball[2] = {}, ballSize = 0.16f, dust = 0, ground = 0, pause = 0;
    float stab = 0, stabAx[3] = {};  // the arm with the knife is a blur: how much, and half its way to and fro (metres)
    float armV[2][3] = {};  // how fast his fists go, metres a second: his arms are drawn out along it
    float hurt = 0, hurtDir[3] = {};  // 0..1: bullets hit him, and the way to where they come from (none: all zero)
    float dashAge = 0;            // s since it ended: what he does after it leaves no streaks
    float dash = 0, dashLen = 0;  // km/h and m: the run-up of an attack, and for half a second after it (its streaks stay in the air)
    float wall = 0;         // 0..1: he runs on a wall and sparks fly where his feet hit it; the wall there and how he moves along it
    float wallP[3] = {}, wallN[3] = {}, wallV[3] = {};
    float slide = 0;        // 0..1: he slides on the ground, and sparks fly from his foot and hand (wallP, wallN, wallV: the ground)
    float calm = 0;         // 0..1: how much of the lightning on his body rests, so that the blows are seen
};

// what is drawn, from the INI (each part can be switched off on its own)
struct Options {
    bool bolts = true, trails = true, vignette = true, flash = true, hud = true, banners = true;
    bool trailGlow = true;           // the soft glow at the body the streaks start in
    float trailWidth = 1.f, trailBright = 1.f;
    float slowTrail = 1.f;  // the streaks at a person's pace in the slowed world (0 = none)
    int quality = 2;                 // 1 low, 2 medium, 3 high
    float boltAmount = 1.f, blueShare = 0.07f, trailLength = 1.f, vignetteStrength = 1.f;
    bool boltDepth = true;           // the bolts behind his body are hidden by it
    bool boltBody = false;           // tests: show the body the bolts are hidden by
    float boltWidth = 1.f, boltBright = 1.f, boltGlow = 1.f;
    bool tint = true;                // a faint orange filter over the whole picture while running
    float tintStrength = 1.f;
    bool hudFelt = true;             // the speedster: the HUD shows the speed against the slowed world
    bool worldLook = true;           // the speedster: the cool look of the slow world
    float worldLookStrength = 1.f;
    bool afterimages = true;         // faint images of the body where it just was
    float afterStrength = 1.f;
    bool vibe = true;                // phasing: the doubles, the shimmer, the light in the door
    float vibeStrength = 1.f, vibeShift = 1.f;
    bool navDistance = true;  // the distance to the destination, in the speedometer
    bool attacks = true;             // the attacks' lightning, rings and ghosts
    float attackBolts = 1.f;         // how much of it is lightning
    bool ghosts = true;              // the ghosts of his arms
    bool air = true, dust = true;    // the bent air about his fists and where a blow lands; dust
    float airStrength = 1.f;
    bool marker = true;              // the ring around the lightning fist's target
    wchar_t fistKeys[64] = L"D-pad \u2192 / Right mouse";  // how it is switched on, for the weapon wheel
    bool spray = true;               // running on water: spray behind the feet and a V-shaped wake
    float sprayAmount = 1.f;
    bool test = false;  // [test]: his way over the water is kept while the overlay is hidden, for test pictures
    float hudX = 0.87f, hudY = 0.86f, hudScale = 1.f, bannerY = 0.20f;
    float pipX = 0.015f, pipY = 0.735f;
};

// ---- the settings menu: menu.cpp says what is in it, the thread draws it
constexpr int kMenuRows = 11, kMenuCats = 11;
struct MenuRow {
    wchar_t label[56] = L"", value[36] = L"";
    char kind = 0;         // 'B' switch, 'F' number, 'C' choice, 'K' key, 'P' pad button, 'A' action
    float frac = 0;        // a number's place in its range, 0..1
    bool on = false;       // a switch
    bool changed = false;  // not the default
    bool clash = false;    // 'K', 'P': another action has the same
    bool hasSwatch = false;  // a colour: shown as a little field
    uint32_t swatch = 0;     // 0xRRGGBB
    float glow = 0;          // just set back: 1 .. 0
};
struct MenuView {
    bool open = false;
    int cat = 0, nCats = 0, sel = 0, nRows = 0, top = 0, total = 0;
    wchar_t cats[kMenuCats][28] = {};
    MenuRow rows[kMenuRows];
    wchar_t help[220] = L"", hint[220] = L"";
    bool capturing = false;  // waiting for a key or a pad button
    bool cursor = false;     // the pointer is shown
    float cx = 0, cy = 0;    // the pointer, pixels of the window
    float scale = 1.f;
    int note = 0;            // counts up with every saved change (a short glow)
    // a question over it all, with two answers
    int ask = 0;             // 0 none
    bool askYes = false;     // which answer is chosen
    wchar_t askTitle[64] = L"", askText[200] = L"";
    // what has been done, large over the rows
    float done = 0;          // how much of it is to be seen, 0..1
    bool doneBad = false;
    wchar_t doneTitle[64] = L"", doneText[200] = L"";
    // the colour wheel
    bool wheel = false;
    float wx = 0, wy = 0, wv = 1;  // the point in the wheel (-1..1, y up) and the brightness
    uint32_t wheelRgb = 0;
    bool hexOn = false;            // its hex value is being typed
    wchar_t wheelTitle[64] = L"", hex[12] = L"";
};
// Where the menu's parts are, in pixels of a W x H window: the thread draws by it, menu.cpp finds what the pointer is on.
struct MenuLayout {
    float u, x0, y0, w, h, catX, catY, catW, catH, rowX, rowY, rowW, rowH, ctlX, ctlW;
};
inline MenuLayout menuLayout(int W, int H, float scale) {
    MenuLayout l;
    l.u = H / 1080.f * scale;
    l.w = 980 * l.u, l.h = 640 * l.u;
    l.x0 = (W - l.w) * 0.5f, l.y0 = (H - l.h) * 0.5f;
    l.catX = l.x0 + 18 * l.u, l.catY = l.y0 + 88 * l.u, l.catW = 232 * l.u, l.catH = 40 * l.u;
    l.rowX = l.x0 + 270 * l.u, l.rowY = l.y0 + 88 * l.u, l.rowW = l.w - 292 * l.u, l.rowH = 40 * l.u;
    l.ctlW = 250 * l.u, l.ctlX = l.rowX + l.rowW - l.ctlW - 14 * l.u;
    return l;
}
// the question's box with its two buttons, and the colour wheel's, both in the middle of the menu
struct AskLayout {
    float x0, y0, w, h, by, bh, bw, noX, yesX;
};
inline AskLayout askLayout(const MenuLayout& l) {
    AskLayout a;
    a.w = 560 * l.u, a.h = 236 * l.u;
    a.x0 = l.x0 + (l.w - a.w) * 0.5f, a.y0 = l.y0 + (l.h - a.h) * 0.5f;
    a.bw = 220 * l.u, a.bh = 46 * l.u, a.by = a.y0 + a.h - a.bh - 24 * l.u;
    a.noX = a.x0 + a.w * 0.5f - a.bw - 10 * l.u, a.yesX = a.x0 + a.w * 0.5f + 10 * l.u;
    return a;
}
struct WheelLayout {
    float x0, y0, w, h, cx, cy, r, bx, by, bw, bh, px, py, pw, ph, hx, hy, hw, hh, okX, noX, btnY, btnW, btnH;
};
inline WheelLayout wheelLayout(const MenuLayout& l) {
    WheelLayout a;
    a.w = 720 * l.u, a.h = 496 * l.u;
    a.x0 = l.x0 + (l.w - a.w) * 0.5f, a.y0 = l.y0 + (l.h - a.h) * 0.5f;
    a.r = 142 * l.u, a.cx = a.x0 + 36 * l.u + a.r, a.cy = a.y0 + 78 * l.u + a.r;
    a.bx = a.x0 + 36 * l.u, a.bw = 2 * a.r, a.bh = 20 * l.u, a.by = a.cy + a.r + 34 * l.u;  // the brightness: a bar under the wheel
    a.px = a.cx + a.r + 40 * l.u, a.py = a.cy - a.r, a.pw = a.x0 + a.w - 36 * l.u - a.px, a.ph = 150 * l.u;  // the preview
    a.hx = a.px, a.hy = a.py + a.ph + 22 * l.u, a.hw = a.pw, a.hh = 44 * l.u;
    a.btnW = (a.pw - 12 * l.u) * 0.5f, a.btnH = 42 * l.u, a.btnY = a.hy + a.hh + 22 * l.u;
    a.okX = a.px, a.noX = a.px + a.btnW + 12 * l.u;
    return a;
}
void setMenu(const MenuView& m);
void size(int& w, int& h);           // the overlay's size in pixels (0 x 0 while it is hidden)

bool start();                        // makes the window and the thread; false when the machine can't
void stop();
bool running();
void setOptions(const Options& o);
void publish(const Frame& f);        // every script tick
void flash(float strength, int colour);            // the whole screen: 0 orange, 1 white-gold
void pulse(float strength);                        // a level change: a beat over the whole screen
// the attacks' lightning (storm.cpp). KIND 0 one of many blows, 1 a punch, 2 the thrown lightning goes off. GROUND: its height there.
void hit(int kind, const float* at, const float* dir, float strength, float ground, float bolts = 1.f);
void thrown(const float* from, const float* to, float strength, float speed, float groundFrom, float groundTo);  // SPEED: metres a second
void burst(float strength);                        // a discharge on the body: many bolts at once
void banner(const wchar_t* text, const wchar_t* sub, double seconds, bool lit);
void combo(int count, int of, double seconds);     // the combo's progress (small pips)
void dump(const wchar_t* path);                    // tests: the next frame as a PNG (on a dark background)
void later(double dt);                             // tests: everything set off counts as set off so much later (a held picture)
void age(double secs);                             // tests: what was set off last counts as this old from now on
void liveAnyFocus(bool on = true);                 // the preview tool, and films of the game in the background: the real overlay window, without the game in front
#ifdef SF_PREVIEW
bool offlineStart(int w, int h);                   // the preview tool: the devices without a window
bool offlineDraw(float dt, int backdrop, const wchar_t* png);  // one picture (backdrop 0 night, 1 day); png may be null
#endif
int takeZaps();                                    // big bolts made since the last call (for the zap sound)
struct Spark {
    int bone;     // the anchor the bolt is at
    float off[3]; // and how far from it, in metres along the world's axes
    int col;      // 0 orange, 2 blue
    float size;   // 0.35 a small one on a limb .. 1 a big one that leaps off
};
int takeSparks(Spark* out, int max);               // the bolts made since the last call, 4 at most (for their light)
void stats(char* out, int size);                   // for the log

}  // namespace sf::gfx
