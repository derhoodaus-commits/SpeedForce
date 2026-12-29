// SpeedForce - which buttons and keys do what: see bind.h.
#include "bind.h"
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <vector>
#include "gamemem.h"
#include "hidpad.h"
#include "test.h"

namespace sf::bind {
namespace {
struct Def {
    const wchar_t* ini;
    uint32_t pad;
    Keys keys;
};
const Def kDef[kActs] = {  // (the same as in tools/settings.py)
    {L"transform", kY, {VK_SHIFT, 'X'}},
    {L"level", kY, {VK_SHIFT, 'X'}},
    {L"slow_motion", kLeft, {VK_SHIFT, 'C'}},
    {L"vibrate", kRB, {VK_SHIFT, 'V'}},
    {L"boost", kRT, {0, VK_MENU}},
    {L"punch", kRT | kUp, {VK_LBUTTON, '1'}},
    {L"vibrating_hand", kRT | kDown, {VK_LBUTTON, '2'}},
    {L"combo", kRT | kRight, {VK_LBUTTON, '3'}},
    {L"lightning_throw", kLT | kRT, {VK_LBUTTON, VK_RBUTTON}},
    {L"knife", kLeft, {0, 'T'}},
    {L"lightning_fist", kRight, {0, VK_RBUTTON}},
    {L"weapon_wheel", kLB, {0, VK_TAB}},
    {L"wall_jump", kA, {0, VK_SPACE}},
    {L"slide", kB, {0, VK_LCONTROL}},
    {L"brake", kLT, {0, VK_LCONTROL}},
    {L"menu", kL3 | kR3, {0, 'O'}},
    {L"reload_ini", 0, {VK_CONTROL, VK_PRIOR}},
    {L"debug_display", 0, {VK_CONTROL, VK_NEXT}},
};
Binding g_b[kActs];

struct Named {
    const wchar_t* name;
    uint32_t code;
};
// (the first name of a code is the one that is written)
const Named kPadNames[] = {
    {L"LT", kLT},         {L"RT", kRT},          {L"LB", kLB},           {L"RB", kRB},           {L"L3", kL3},         {L"R3", kR3},         {L"A", kA},
    {L"B", kB},           {L"X", kX},            {L"Y", kY},             {L"DpadUp", kUp},       {L"DpadDown", kDown}, {L"DpadLeft", kLeft}, {L"DpadRight", kRight},
    {L"Back", kBack},     {L"Start", kStart},    {L"L2", kLT},           {L"R2", kRT},           {L"L1", kLB},         {L"R1", kRB},         {L"Cross", kA},
    {L"Circle", kB},      {L"Square", kX},       {L"Triangle", kY},      {L"Share", kBack},      {L"Options", kStart}, {L"View", kBack},     {L"Menu", kStart},
};
const Named kKeyNames[] = {
    {L"LMB", VK_LBUTTON},      {L"RMB", VK_RBUTTON},    {L"MMB", VK_MBUTTON},      {L"Mouse4", VK_XBUTTON1},  {L"Mouse5", VK_XBUTTON2}, {L"Shift", VK_SHIFT},
    {L"Ctrl", VK_CONTROL},     {L"Alt", VK_MENU},       {L"LShift", VK_LSHIFT},    {L"RShift", VK_RSHIFT},    {L"LCtrl", VK_LCONTROL},  {L"RCtrl", VK_RCONTROL},
    {L"LAlt", VK_LMENU},       {L"RAlt", VK_RMENU},     {L"Space", VK_SPACE},      {L"Tab", VK_TAB},          {L"Enter", VK_RETURN},    {L"Backspace", VK_BACK},
    {L"CapsLock", VK_CAPITAL}, {L"ScrollLock", VK_SCROLL}, {L"PageUp", VK_PRIOR},  {L"PageDown", VK_NEXT},    {L"Home", VK_HOME},       {L"End", VK_END},
    {L"Insert", VK_INSERT},    {L"Delete", VK_DELETE},  {L"Up", VK_UP},            {L"Down", VK_DOWN},        {L"Left", VK_LEFT},       {L"Right", VK_RIGHT},
    {L"Num*", VK_MULTIPLY},    {L"Num+", VK_ADD},       {L"Num-", VK_SUBTRACT},    {L"Num/", VK_DIVIDE},      {L"Num,", VK_DECIMAL},    {L"NumLock", VK_NUMLOCK},
};

std::wstring trim(std::wstring s) {
    while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    return s;
}
bool nothing(const std::wstring& s) { return _wcsicmp(s.c_str(), L"none") == 0 || s == L"0" || s == L"-"; }
std::vector<std::wstring> parts(const std::wstring& s) {
    std::vector<std::wstring> out;
    std::wstring one;
    for (size_t i = 0; i <= s.size(); i++) {
        // ("Num+" is a key: a plus right after "Num" belongs to it)
        const bool sep = i == s.size() || (s[i] == L'+' && !(_wcsicmp(trim(one).c_str(), L"Num") == 0));
        if (!sep) one += s[i];
        else out.push_back(trim(one)), one.clear();
    }
    return out;
}
int keyCode(const std::wstring& s) {
    for (const Named& n : kKeyNames)
        if (_wcsicmp(s.c_str(), n.name) == 0) return static_cast<int>(n.code);
    if (s.size() == 1 && s[0] < 128 && iswalnum(s[0])) return towupper(s[0]);
    if (s.size() == 7 && _wcsnicmp(s.c_str(), L"Numpad", 6) == 0 && iswdigit(s[6])) return VK_NUMPAD0 + (s[6] - L'0');
    if (s.size() >= 2 && s.size() <= 3 && towupper(s[0]) == L'F' && iswdigit(s[1])) {
        const int f = _wtoi(s.c_str() + 1);
        return f >= 1 && f <= 24 ? VK_F1 + f - 1 : 0;
    }
    if (s.size() > 2 && s[0] == L'0' && towlower(s[1]) == L'x') {
        wchar_t* end = nullptr;
        const long v = wcstol(s.c_str(), &end, 16);
        return end && !*end && v > 0 && v < 255 ? static_cast<int>(v) : 0;
    }
    return 0;
}
std::wstring keyText(int vk) {
    for (const Named& n : kKeyNames)
        if (static_cast<int>(n.code) == vk) return n.name;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return L"Numpad" + std::to_wstring(vk - VK_NUMPAD0);
    wchar_t b[16];
    swprintf(b, 16, L"0x%02X", vk);
    return b;
}
int count(uint32_t m) {
    int n = 0;
    for (; m; m &= m - 1) n++;
    return n;
}
bool isMouse(int vk) { return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2; }

// ---- reading
constexpr double kEarly = 0.45;  // a direction pressed this long before the trigger still belongs to it
constexpr int kBits = 18;
uint32_t g_down = 0, g_went = 0;
double g_at[kBits], g_upAt[kBits];
bool g_twice[kBits];
float g_lt = 0, g_rt = 0, g_lx = 0, g_ly = 0, g_rx = 0, g_ry = 0;
bool g_haveRight = false;
const char* g_source = "none";
int g_way = 0;
bool g_blind = false;
int g_padN[kActs], g_keyN[kActs];
std::atomic<int> g_keyCount[kActs];
std::atomic<uint32_t> g_vhDown{0}, g_vhWent{0};  // pad buttons ViceHook passes on as keys
std::atomic<int> g_lastKey{0};
std::atomic<double> g_lastKeyAt{-10.0};
std::atomic<double> g_keyAt[256];
std::atomic<bool> g_mouseWent[8];
double g_keysBusy = -10;  // a key or mouse button was down then: VODKA plays it to the game as a pad

uint32_t h(const char* n) { return joaat(n); }
float game(uint32_t hash) {
    float v = 0;
    if (gamemem::control(hash, v)) return v;
    g_blind = true;  // (only what isn't kept from the game can be read then)
    return PAD::GET_CONTROL_NORMAL(0, hash);
}
// The pad as the game sees it. Measured button by button (2026-12-26): the front end's controls answer for every button,
// also while the gameplay's are kept from the game.
uint32_t gamePad(float& lt, float& rt, float& lx, float& ly, float& rx, float& ry) {
    static const struct {
        uint32_t bit, a, b, c;  // c: at times (the wheel open, a menu of the game's in charge) only these names answer, measured
    } map[] = {{kA, h("INPUT_FRONTEND_RDOWN"), h("INPUT_FRONTEND_ACCEPT"), h("INPUT_GAME_MENU_ACCEPT")}, {kB, h("INPUT_FRONTEND_RRIGHT"), h("INPUT_FRONTEND_CANCEL"), h("INPUT_GAME_MENU_CANCEL")},
               {kX, h("INPUT_FRONTEND_RLEFT"), h("INPUT_FRONTEND_X"), h("INPUT_GAME_MENU_OPTION")},      {kY, h("INPUT_FRONTEND_RUP"), h("INPUT_FRONTEND_Y"), h("INPUT_GAME_MENU_EXTRA_OPTION")},
               {kUp, h("INPUT_FRONTEND_UP"), 0, h("INPUT_GAME_MENU_UP")},                            {kDown, h("INPUT_FRONTEND_DOWN"), 0, h("INPUT_GAME_MENU_DOWN")},
               {kLeft, h("INPUT_FRONTEND_LEFT"), 0, h("INPUT_GAME_MENU_LEFT")},                        {kRight, h("INPUT_FRONTEND_RIGHT"), 0, h("INPUT_GAME_MENU_RIGHT")},
               {kLB, h("INPUT_FRONTEND_LB"), h("INPUT_PICKUP"), h("INPUT_GAME_MENU_TAB_LEFT")},            {kRB, h("INPUT_FRONTEND_RB"), h("INPUT_COVER"), h("INPUT_GAME_MENU_TAB_RIGHT")},
               {kL3, h("INPUT_FRONTEND_LS"), 0, 0},                            {kR3, h("INPUT_FRONTEND_RS"), 0, 0},
               {kStart, h("INPUT_FRONTEND_PAUSE"), 0, 0},                      {kBack, h("INPUT_FRONTEND_SELECT"), 0, 0}};
    static const uint32_t aim = h("INPUT_AIM"), flt = h("INPUT_FRONTEND_LT"), att = h("INPUT_ATTACK"), frt = h("INPUT_FRONTEND_RT"), ax = h("INPUT_FRONTEND_AXIS_X"),
                          ay = h("INPUT_FRONTEND_AXIS_Y"), bx = h("INPUT_FRONTEND_RIGHT_AXIS_X"), by = h("INPUT_FRONTEND_RIGHT_AXIS_Y");
    static const uint32_t wheelCtl = h("INPUT_OPEN_WHEEL_MENU"), tab = h("INPUT_GAME_MENU_TAB_LEFT");
    const bool wheel = game(wheelCtl) > 0.5f || game(tab) > 0.5f;
    static const uint32_t mx = h("INPUT_MOVE_LR"), my = h("INPUT_MOVE_UD");
    lt = std::max(game(aim), game(flt)), rt = std::max(game(att), game(frt));
    lx = game(ax), ly = -game(ay), rx = game(bx), ry = -game(by);
    const bool pushed = std::fabs(lx) + std::fabs(ly) + std::fabs(game(mx)) + std::fabs(game(my)) > 0.3f;  // (the stick moves in menus as the D-pad does)
    uint32_t m = 0;
    for (const auto& e : map)
        if (game(e.a) > 0.5f || (e.b && game(e.b) > 0.5f) || (e.c && (!pushed || !(e.bit & (kUp | kDown | kLeft | kRight))) && game(e.c) > 0.5f)) m |= e.bit;
    // Both sticks pressed within a tenth of a second are one action of the game's own: it says so for one tick and takes the two
    // buttons for itself. As long as they are held only the sprint (L3) still answers (measured 2026-12-26).
    static const uint32_t both = h("INPUT_SPECIAL_ABILITY"), sprint = h("INPUT_SPRINT");
    static int chord = 0;  // ticks it may go without the sprint
    if (game(both) > 0.5f) chord = 4;
    else if (chord && game(sprint) > 0.5f) chord = 2;
    else if (chord) chord--;
    if (chord) m |= kL3 | kR3;
    if (wheel) {
        static const uint32_t nx = h("INPUT_RADIAL_MENU_NAV_LR"), ny = h("INPUT_RADIAL_MENU_NAV_UD");
        const float x = game(nx), y = -game(ny);
        if (std::fabs(x) + std::fabs(y) > std::fabs(rx) + std::fabs(ry)) rx = x, ry = y;
    }
    return m;
}
bool anyKeyDown() {
    if (!gameInFront()) return false;
    for (int vk = 1; vk < 0xC3; vk++) {
        if (vk == 3 || vk == 7 || (vk >= 0x0A && vk <= 0x0B) || vk == VK_CAPITAL || vk == VK_NUMLOCK) continue;
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    }
    return false;
}
uint32_t vhBit(int vk) {
    static const uint32_t bits[] = {kA, kB, kX, kY, kRB, kLB, kLT, kRT, kUp, kDown, kLeft, kRight, kStart, kBack, kL3, kR3};
    return vk >= 0xC3 && vk <= 0xD2 ? bits[vk - 0xC3] : 0;
}
// Another action needs these buttons and more, and all of them are down: it is meant, not this one.
bool shadowed(int a, uint32_t now) {
    for (int b = 0; b < kActs; b++)
        if (b != a && g_b[b].pad != g_b[a].pad && (g_b[b].pad & g_b[a].pad) == g_b[a].pad && (now & g_b[b].pad) == g_b[b].pad) return true;
    return false;
}
bool sameKey(int vk, int want) {
    if (vk == want) return true;
    if (want == VK_SHIFT) return vk == VK_LSHIFT || vk == VK_RSHIFT;
    if (want == VK_CONTROL) return vk == VK_LCONTROL || vk == VK_RCONTROL;
    if (want == VK_MENU) return vk == VK_LMENU || vk == VK_RMENU;
    return false;
}
// Presses that are told apart by where or how they are made.
bool apart(int a, int b) {
    const auto pair = [&](int x, int y) { return (a == x && b == y) || (a == y && b == x); };
    if (pair(Transform, Level)) return true;                          // five presses, one press
    if (pair(Slow, Knife)) return true;                               // two presses, one press
    if (a == Fist || b == Fist || a == Wheel || b == Wheel) return true;  // only in the wheel; the game's own button
    if (a == WallJump || b == WallJump) return true;                  // only on a wall
    if (pair(Brake, Bolt)) return true;
    if (pair(Brake, Slide)) return true;                              // a tap, or held
    return false;
}
// a press on the keyboard: which actions it is
void keyPress(int vk, double t) {
    if (vk > 0 && vk < 256) g_keyAt[vk] = t;
    for (int a = 0; a < kActs; a++) {
        const Keys& k = g_b[a].keys;
        if (!k.key) continue;
        bool hit = false;
        if (sameKey(vk, k.key)) {
            if (k.hold) hit = keyHeld(k.hold);
            else {  // alone: not when the same key together with one that is held means something else
                hit = true;
                for (int b = 0; b < kActs; b++)
                    if (b != a && g_b[b].keys.key == k.key && g_b[b].keys.hold && keyHeld(g_b[b].keys.hold)) hit = false;
            }
        } else if (k.hold && isMouse(k.hold) && vk == k.hold) {  // the mouse button after its key
            hit = keyHeld(k.key) || (k.key > 0 && k.key < 256 && t - g_keyAt[k.key].load() < kEarly);
        }
        if (hit) g_keyCount[a]++;
    }
}
}  // namespace

const Binding& of(Act a) { return g_b[a]; }
const wchar_t* iniName(Act a) { return kDef[a].ini; }
Act find(const wchar_t* iniKey, bool& pad) {
    const std::wstring s = iniKey;
    for (int a = 0; a < kActs; a++) {
        const std::wstring n = kDef[a].ini;
        if (_wcsicmp(s.c_str(), (n + L"_pad").c_str()) == 0) return pad = true, static_cast<Act>(a);
        if (_wcsicmp(s.c_str(), (n + L"_key").c_str()) == 0) return pad = false, static_cast<Act>(a);
    }
    return kNone;
}
bool parsePad(const std::wstring& s, uint32_t& mask) {
    if (nothing(s)) return mask = 0, true;
    uint32_t all = 0;
    for (std::wstring one : parts(s)) {
        one.erase(std::remove(one.begin(), one.end(), L'_'), one.end());
        uint32_t code = 0;
        for (const Named& n : kPadNames)
            if (_wcsicmp(one.c_str(), n.name) == 0) code = n.code;
        if (!code) return false;
        all |= code;
    }
    if (!all || count(all) > 3) return false;
    return mask = all, true;
}
bool parseKeys(const std::wstring& s, Keys& k) {
    if (nothing(s)) return k = Keys{}, true;
    const auto p = parts(s);
    if (p.empty() || p.size() > 2) return false;
    Keys out;
    out.key = keyCode(p.back());
    if (p.size() == 2) out.hold = keyCode(p[0]);
    if (!out.key || (p.size() == 2 && !out.hold)) return false;
    return k = out, true;
}
std::wstring padText(uint32_t mask) {
    std::wstring s;
    uint32_t done = 0;
    for (const Named& n : kPadNames)
        if ((mask & n.code) && !(done & n.code)) s += (s.empty() ? L"" : L"+") + std::wstring(n.name), done |= n.code;
    return s.empty() ? L"None" : s;
}
std::wstring keysText(const Keys& k) {
    if (!k.key) return L"None";
    return (k.hold ? keyText(k.hold) + L"+" : L"") + keyText(k.key);
}
void load() {
    for (int a = 0; a < kActs; a++) {
        Binding b{kDef[a].pad, kDef[a].keys};
        const std::wstring kp = std::wstring(kDef[a].ini) + L"_pad", kk = std::wstring(kDef[a].ini) + L"_key";
        const std::wstring p = iniGet(L"controls", kp.c_str()), k = iniGet(L"controls", kk.c_str());
        if (!p.empty() && !parsePad(p, b.pad)) log("config: [controls] %ls = %ls is no button I know: the usual one stays", kp.c_str(), p.c_str());
        if (!k.empty() && !parseKeys(k, b.keys)) log("config: [controls] %ls = %ls is no key I know: the usual one stays", kk.c_str(), k.c_str());
        g_b[a] = b;
    }
}
Act clash(Act a, uint32_t pad) {
    if (!pad) return kNone;
    for (int b = 0; b < kActs; b++)
        if (b != a && g_b[b].pad == pad && !apart(a, b)) return static_cast<Act>(b);
    return kNone;
}
Act clash(Act a, const Keys& k) {
    if (!k.key) return kNone;
    for (int b = 0; b < kActs; b++)
        if (b != a && g_b[b].keys.key == k.key && g_b[b].keys.hold == k.hold && !apart(a, b)) return static_cast<Act>(b);
    return kNone;
}

void onKey(int vk, bool isDown, bool repeat) {
    if (const uint32_t bit = vhBit(vk)) {
        if (isDown) {
            g_vhDown |= bit;
            if (!repeat) g_vhWent |= bit;
        } else g_vhDown &= ~bit;
        return;
    }
    if (!isDown || repeat) return;
    g_lastKey = vk, g_lastKeyAt = now();
    keyPress(vk, now());
}
void onMouse(int vk) {
    if (vk > 0 && vk < 8) g_mouseWent[vk] = true;
}
int lastKeyDown(double& at) { return at = g_lastKeyAt, g_lastKey.load(); }

bool g_testLog = false;
void testLog(bool on) { g_testLog = on; }
void tick(double t, const VhPad& pad, bool havePad) {
    // the mouse buttons, on the script's thread
    for (int vk = 1; vk < 8; vk++)
        if (g_mouseWent[vk].exchange(false) && (gameInFront() || test::recent())) onKey(vk, true, false);
    uint32_t d = 0, extra = 0;
    float lt = 0, rt = 0, lx = 0, ly = 0, rx = 0, ry = 0;
    bool right = false;
    g_source = "none", g_way = 0;
    if (havePad) {
        d |= pad.buttons & 0xF3FF;
        lt = pad.leftTrigger / 255.f, rt = pad.rightTrigger / 255.f;
        lx = pad.thumbLX / 32767.f, ly = pad.thumbLY / 32767.f, rx = pad.thumbRX / 32767.f, ry = pad.thumbRY / 32767.f;
        right = true;
        g_source = "ViceHook", g_way = 1;
    }
    d |= g_vhDown.load(), extra |= g_vhWent.exchange(0);
    bool hid = false;
    {
        float hx, hy, l2, r2;
        unsigned hb;
        const uint32_t quick = hidpad::takeWent();
        if (cfg.hidSticks && hidpad::state(hx, hy, l2, r2, hb)) {
            hid = true;
            d |= hidpad::xinput(), extra |= quick;
            lt = std::max(lt, l2), rt = std::max(rt, r2);
            if (std::fabs(hx) + std::fabs(hy) > std::fabs(lx) + std::fabs(ly)) lx = hx, ly = hy;
            float x, y;
            if (hidpad::right(x, y)) {
                right = true;
                if (std::fabs(x) + std::fabs(y) > std::fabs(rx) + std::fabs(ry)) rx = x, ry = y;
            }
            g_source = "the pad itself", g_way = 2;
        }
    }
    // The game's controls: only when nothing else reads a pad, and not while a key or mouse button is down (VODKA hands the
    // keyboard to the game as a pad).
    if (anyKeyDown()) g_keysBusy = t;
    if (!havePad && !hid && t - g_keysBusy > 0.15) {
        d |= gamePad(lt, rt, lx, ly, rx, ry);
        right = true;
        g_source = "the game's controls", g_way = 3;
        // as the wheel opens the game reads LB under another name: for a tick or two it answers under neither
        static double lbAt = -10;
        if (d & kLB) lbAt = t;
        else if (t - lbAt < 0.12) d |= kLB;
    }
    test::triggers(lt, rt);
    test::rightStick(rx, ry, right);
    if (lt > ((g_down & kLT) ? 0.18f : 0.28f)) d |= kLT;
    if (rt > ((g_down & kRT) ? 0.18f : 0.28f)) d |= kRT;
    uint32_t w = (d & ~g_down) | extra;
    for (int i = 0; i < kBits; i++) {
        const uint32_t bit = 1u << i;
        if (!(w & bit)) continue;
        if (t - g_at[i] < 0.09) {  // two ways may see one press in different ticks
            w &= ~bit;
            continue;
        }
        g_twice[i] = t - g_at[i] < 0.5;
        g_at[i] = t;
    }
    static int lastWay = 0;
    if (cfg.test && g_testLog && g_way != lastWay) {
        int vk = 1;
        while (vk < 0xC3 && !(GetAsyncKeyState(vk) & 0x8000)) vk++;
        log("pad: read by way %d now (was %d): pad %d, hid %d, key down %x, busy %.2f s ago", g_way, lastWay, havePad, hid, vk, t - g_keysBusy);
    }
    lastWay = g_way;
    if (cfg.test && g_testLog && d != g_down) log("pad: way %d, down %ls (was %ls), new %ls", g_way, padText(d).c_str(), padText(g_down).c_str(), padText(w).c_str());
    g_down = d, g_went = w;
    g_lt = lt, g_rt = rt, g_lx = clampf(lx, -1.f, 1.f), g_ly = clampf(ly, -1.f, 1.f), g_rx = clampf(rx, -1.f, 1.f), g_ry = clampf(ry, -1.f, 1.f);
    g_haveRight = right;
    // ---- which actions
    const uint32_t now = d | w;
    for (int a = 0; a < kActs; a++) {
        g_padN[a] = 0;
        g_keyN[a] = g_keyCount[a].exchange(0);
        const uint32_t m = g_b[a].pad;
        if (!m || !(w & m)) continue;
        bool hit = (now & m) == m;
        const uint32_t trig = m & (kLT | kRT);
        if (!hit && trig && trig != m && (now & trig) == trig) {  // R2 a moment after the direction
            hit = true;
            for (int i = 0; i < kBits; i++)
                if ((m & (1u << i)) && !(now & (1u << i)) && (t - g_at[i] > kEarly || g_twice[i])) hit = false;
        }
        if (hit && !shadowed(a, now)) g_padN[a] = 1;
    }
}
void drop() {
    g_went = 0;
    for (int a = 0; a < kActs; a++) g_padN[a] = g_keyN[a] = 0;
}
uint32_t down() { return g_down; }
uint32_t went() { return g_went; }
float lt() { return g_lt; }
float rt() { return g_rt; }
void leftStick(float& x, float& y) { x = g_lx, y = g_ly; }
bool rightStick(float& x, float& y) { return x = g_rx, y = g_ry, g_haveRight; }
const char* source() { return g_source; }
int way() { return g_way; }
bool blind() { return g_blind; }
int padPresses(Act a) { return g_padN[a]; }
int keyPresses(Act a) { return g_keyN[a]; }
int presses(Act a) { return g_padN[a] + g_keyN[a]; }
bool padHeld(Act a) { return g_b[a].pad && (g_down & g_b[a].pad) == g_b[a].pad; }
bool keysHeld(Act a) {
    const Keys& k = g_b[a].keys;
    return k.key && keyHeld(k.key) && (!k.hold || keyHeld(k.hold));
}
bool held(Act a) { return padHeld(a) || keysHeld(a); }

void keepFromGame(Act a) {
    // what the game does with a button on foot (measured, 2026-12-26). Not A, LB, the sticks and the triggers: running,
    // the weapon wheel, looking and shooting go on whatever is set on them.
    static const struct {
        uint32_t bit, off[6];
    } map[] = {{kX, {h("INPUT_RELOAD"), h("INPUT_MELEE_ATTACK"), h("INPUT_MELEE_ATTACK_HEAVY"), h("INPUT_INTERACT_NEG"), h("INPUT_INTERACT_LOCKON_NEG"), 0}},
               {kB, {h("INPUT_MELEE_BLOCK"), h("INPUT_MELEE_GRAPPLE"), h("INPUT_MELEE_ATTACK"), 0, 0, 0}},
               {kUp, {h("INPUT_TOGGLE_WEAPON_SCOPE"), h("INPUT_WEAPON_SPECIAL"), h("INPUT_INTERACT_OPTION1"), h("INPUT_PHONE"), 0, 0}},
               {kDown, {h("INPUT_DROP_WEAPON"), h("INPUT_INTERACT_OPTION2"), 0, 0, 0, 0}},
               {kLeft, {h("INPUT_PLAYER_MENU"), h("INPUT_CONTEXT_SECONDARY"), h("INPUT_SWITCH_SHOULDER"), 0, 0, 0}},
               {kRight, {h("INPUT_DETONATE"), h("INPUT_CONTEXT"), h("INPUT_TALK"), h("INPUT_WEAPON_SPECIAL_TWO"), h("INPUT_QUICK_USE_ITEM"), 0}},
               {kRB, {h("INPUT_COVER"), h("INPUT_SURRENDER"), h("INPUT_SWITCH_CHARACTER"), 0, 0, 0}},
               {kR3, {h("INPUT_LOOK_BEHIND"), 0, 0, 0, 0, 0}}};
    const uint32_t m = g_b[a].pad;
    // The game may act on a press before a script has seen it. Its quick menu and the change of shoulder are of no use to
    // him anyway, so they stay off all the time; the second choice of a prompt (a shop) only while the button is down.
    if (m == kLeft) PAD::DISABLE_CONTROL_ACTION(0, h("INPUT_PLAYER_MENU"), TRUE), PAD::DISABLE_CONTROL_ACTION(0, h("INPUT_SWITCH_SHOULDER"), TRUE);
    if (!m || (g_down & m) != m) return;
    for (const auto& e : map)
        if (m & e.bit)
            for (uint32_t c : e.off)
                if (c) PAD::DISABLE_CONTROL_ACTION(0, c, TRUE);
}
void blockKeys(Act a) {
    const Keys& k = g_b[a].keys;
    if (k.key && !isMouse(k.key) && (!k.hold || keyHeld(k.hold))) blockGameKey(k.key);
}
}  // namespace sf::bind
