// SpeedForce - the settings menu in the game. See menu.h.
#include "menu.h"
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <string>
#include <vector>
#include "bind.h"
#include "gfx.h"
#include "lang.h"
#include "tone.h"

namespace sf::menu {
namespace {

struct Item {
    int cat;
    const wchar_t* sec;
    const wchar_t* key;
    char kind;  // 'B' switch, 'F' number, 'C' choice, 'L' the language, 'W' a colour, 'K' keys and 'P' pad buttons of an action
    float lo, hi, step;
    int dec;
    const wchar_t* unit;
    const wchar_t* label;
    const wchar_t* help;
    const wchar_t* choices;  // 'C': "value=Label|value=Label"
    const wchar_t* def;      // as the INI the mod ships with has it
};
#include "menu_items.inc"
constexpr int kNItems = static_cast<int>(sizeof(kItems) / sizeof(kItems[0]));
constexpr int kNCats = static_cast<int>(sizeof(kCats) / sizeof(kCats[0]));

// a row of the open category: an entry, or one of the two resets at its end
struct Row {
    int item;    // index into kItems, or -1
    int action;  // 1 this category to the defaults, 2 everything
    std::wstring val;  // the value as the INI has it
};
std::vector<Row> g_rows;
bool g_open = false;
std::atomic<bool> g_openA{false};
int g_cat = 0, g_sel = 0, g_top = 0, g_note = 0;
bool g_capture = false;
double g_captureAt = 0, g_closedAt = -10, g_openedAt = -10;
// the question before anything is set back, and the answer that it was done
int g_ask = 0;  // 1 this category, 2 everything
bool g_askYes = false;
double g_askAt = 0;
std::wstring g_doneTitle, g_doneText;
bool g_doneBad = false;
double g_doneAt = -10;
constexpr double kDone = 3.2;   // seconds it stays
std::vector<int> g_justReset;   // the entries whose value it changed: they glow for a moment
// the colour wheel
int g_wheel = -1;               // the entry whose colour it is, or -1
float g_wx = 0, g_wy = 0, g_wv = 1;
std::wstring g_wOld, g_wOldChoice, g_hex;
bool g_hexOn = false;
int g_wDrag = 0;                // 1 the wheel, 2 the brightness
bool g_letGo = false;           // the button that opened the question or the wheel has to be let go first
double g_wheelT = 0;
std::wstring g_msg;
double g_msgUntil = 0;
bool g_sentClosed = true;
// changes wait a moment before they are written (a slider held down changes many times a second)
std::vector<int> g_pending;
double g_lastWrite = 0;
// the pointer
bool g_cursor = false;
float g_cx = 0, g_cy = 0;
int g_drag = -1;
std::atomic<int> g_mdx{0}, g_mdy{0}, g_mDown{0}, g_mRight{0}, g_mWheel{0};
std::atomic<bool> g_mHeld{false};
// held directions and buttons (edges and repeats)
enum { nUp = 1, nDown = 2, nLeft = 4, nRight = 8, nOk = 16, nBack = 32, nPrev = 64, nNext = 128, nDef = 256 };
unsigned g_navPrev = 0;
double g_navSince = 0, g_navNext = 0;
double g_holdSince = 0;
bool g_holdDone = false;
unsigned g_testNav = 0;  // from a test command, for one tick
uint32_t g_testPad = 0;
// asking for buttons or keys
uint32_t g_capOld = 0, g_capAll = 0;  // held since before the asking began (they don't count); pressed together since
double g_capSince = 0;
int g_capHold = 0;                    // a key or mouse button that is down and may be the held one of two
bool g_capDone = false;               // the keyboard's answer is there
bind::Keys g_capKeys;
std::atomic<int> g_capMouse{0};       // a mouse button went down (+) or up (-), from the hook's thread
uint32_t g_ctl[48];
int g_nCtl = 0;

// ---- values
float num(const std::wstring& s) { return static_cast<float>(_wtof(s.c_str())); }
bool sameText(const std::wstring& a, const wchar_t* b) { return _wcsicmp(a.c_str(), b) == 0; }

std::wstring fmt(float v, int dec) {
    wchar_t b[32];
    swprintf(b, 32, L"%.*f", dec, v);
    return b;
}
struct Choice {
    std::wstring value, label;
};
// the texts: English in menu_items.inc, other languages from their file
std::string textKey(const Item& it, const char* what = "") {
    std::string k = "menu.";
    for (const wchar_t* p = it.sec; *p; p++) k += static_cast<char>(*p);
    k += '.';
    for (const wchar_t* p = it.key; *p; p++) k += static_cast<char>(*p);
    return k + what;
}
const wchar_t* labelOf(const Item& it) { return lang::w(textKey(it).c_str(), it.label); }
const wchar_t* helpOf(const Item& it) { return it.help[0] ? lang::w(textKey(it, ".help").c_str(), it.help) : L""; }
const wchar_t* catOf(int i) { return lang::w(("menu.category" + std::to_string(i)).c_str(), kCats[i]); }
std::vector<Choice> split(const std::wstring& s) {
    std::vector<Choice> out;
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find(L'|', p);
        if (e == std::wstring::npos) e = s.size();
        const std::wstring part = s.substr(p, e - p);
        const size_t q = part.find(L'=');
        if (q != std::wstring::npos) out.push_back({part.substr(0, q), part.substr(q + 1)});
        p = e + 1;
    }
    return out;
}
std::vector<Choice> choices(const Item& it) {
    std::vector<Choice> out;
    if (it.kind == 'L') {
        for (const auto& l : lang::all()) out.push_back({l.name, l.title});
        return out;
    }
    out = split(it.choices);
    const auto own = split(lang::w(textKey(it, ".choices").c_str(), it.choices));  // (only what a choice is called comes from there)
    for (auto& c : out)
        for (const auto& o : own)
            if (o.value == c.value) c.label = o.label;
    return out;
}
int choiceIndex(const std::vector<Choice>& c, const std::wstring& v) {
    for (size_t i = 0; i < c.size(); i++)
        if (sameText(v, c[i].value.c_str())) return static_cast<int>(i);
    for (size_t i = 0; i < c.size(); i++)
        if (iswdigit(c[i].value[0]) && !v.empty() && iswdigit(v[0]) && num(c[i].value) == num(v)) return static_cast<int>(i);
    return 0;
}
bool binds(const Item& it) { return it.kind == 'K' || it.kind == 'P'; }
bind::Act actOf(const Item& it) {
    bool pad = false;
    return bind::find(it.key, pad);
}
bool isDefault(const Item& it, const std::wstring& v) {
    if (it.kind == 'P') {
        uint32_t a = 0, b = 0;
        return bind::parsePad(v, a) && bind::parsePad(it.def, b) && a == b;
    }
    if (it.kind == 'K') {
        bind::Keys a, b;
        return bind::parseKeys(v, a) && bind::parseKeys(it.def, b) && a.key == b.key && a.hold == b.hold;
    }
    if (it.kind == 'L' || it.kind == 'C') return choiceIndex(choices(it), v) == choiceIndex(choices(it), it.def);
    if (it.kind == 'W') {
        uint32_t a = 0, b = 1;
        return parseHex(v, a) && parseHex(it.def, b) && a == b;
    }
    return std::fabs(num(v) - num(it.def)) < 0.5f * (it.kind == 'F' ? std::max(0.0001f, it.step) : 1.f);
}
// how a key or a pad button is called on the screen
std::wstring shownKeys(const std::wstring& v) {
    static const struct {
        int vk;
        const char* key;
        const wchar_t* en;
    } names[] = {{VK_PRIOR, "key.pageup", L"Page Up"},     {VK_NEXT, "key.pagedown", L"Page Down"}, {VK_INSERT, "key.insert", L"Insert"},   {VK_DELETE, "key.delete", L"Delete"},
                 {VK_HOME, "key.home", L"Home"},           {VK_END, "key.end", L"End"},             {VK_CONTROL, "key.ctrl", L"Ctrl"},      {VK_LCONTROL, "key.lctrl", L"Left Ctrl"},
                 {VK_RCONTROL, "key.rctrl", L"Right Ctrl"}, {VK_SPACE, "key.space", L"Space"},      {VK_LSHIFT, "key.lshift", L"Left Shift"}, {VK_RSHIFT, "key.rshift", L"Right Shift"},
                 {VK_CAPITAL, "key.caps", L"Caps Lock"},   {VK_SCROLL, "key.scroll", L"Scroll Lock"}, {VK_LBUTTON, "key.lmb", L"Left mouse"}, {VK_RBUTTON, "key.rmb", L"Right mouse"},
                 {VK_MBUTTON, "key.mmb", L"Mouse wheel"},  {VK_XBUTTON1, "key.mouse4", L"Mouse 4"}, {VK_XBUTTON2, "key.mouse5", L"Mouse 5"}, {VK_BACK, "key.backspace", L"Backspace"},
                 {VK_RETURN, "key.enter", L"Enter"},       {VK_UP, "key.up", L"\u2191"},            {VK_DOWN, "key.down", L"\u2193"},       {VK_LEFT, "key.left", L"\u2190"},
                 {VK_RIGHT, "key.right", L"\u2192"}};
    bind::Keys k;
    if (!bind::parseKeys(v, k)) return v;
    if (!k.key) return TR("key.none", "\u2013");
    const auto one = [&](int vk) -> std::wstring {
        for (const auto& n : names)
            if (n.vk == vk) return lang::w(n.key, n.en);
        return bind::keysText({0, vk});
    };
    return (k.hold ? one(k.hold) + L" + " : L"") + one(k.key);
}
std::wstring shownPad(const std::wstring& v) {
    static const struct {
        uint32_t bit;
        const char* key;
        const wchar_t* en;
    } names[] = {{bind::kLT, "pad.lt", L"LT/L2"},          {bind::kRT, "pad.rt", L"RT/R2"},          {bind::kLB, "pad.lb", L"LB/L1"},      {bind::kRB, "pad.rb", L"RB/R1"},
                 {bind::kL3, "pad.l3", L"L3"},             {bind::kR3, "pad.r3", L"R3"},             {bind::kA, "pad.a", L"A/Cross"},      {bind::kB, "pad.b", L"B/Circle"},
                 {bind::kX, "pad.x", L"X/Square"},         {bind::kY, "pad.y", L"Y/Triangle"},       {bind::kUp, "pad.up", L"D-pad \u2191"}, {bind::kDown, "pad.down", L"D-pad \u2193"},
                 {bind::kLeft, "pad.left", L"D-pad \u2190"}, {bind::kRight, "pad.right", L"D-pad \u2192"}, {bind::kBack, "pad.back", L"Back/Share"}, {bind::kStart, "pad.start", L"Start/Options"}};
    uint32_t m = 0;
    if (!bind::parsePad(v, m)) return v;
    if (!m) return TR("key.none", "\u2013");
    std::wstring all;
    for (const auto& n : names)
        if (m & n.bit) all += (all.empty() ? L"" : L" + ") + std::wstring(lang::w(n.key, n.en));
    return all;
}
std::wstring shown(const Item& it, const std::wstring& v) {
    if (it.kind == 'B') return num(v) != 0 ? TR("menu.on", "On") : TR("menu.off", "Off");
    if (it.kind == 'C' || it.kind == 'L') {
        const auto c = choices(it);
        return c.empty() ? v : c[choiceIndex(c, v)].label;
    }
    if (it.kind == 'W') return v.empty() || v[0] == L'#' ? v : L"#" + v;
    if (it.kind == 'K') return shownKeys(v);
    if (it.kind == 'P') return shownPad(v);
    std::wstring s = fmt(num(v), it.dec);
    if (lang::comma())
        for (wchar_t& ch : s)
            if (ch == L'.') ch = L',';
    if (it.unit[0]) s += (it.unit[0] == L'x' || it.unit[0] == L'\u00B0' ? L"" : L" ") + std::wstring(it.unit);
    return s;
}

void say(const wchar_t* text, double t, double secs = 2.5) {
    g_msg = text;
    g_msgUntil = t + secs;
}

void buildRows() {
    g_rows.clear();
    for (int i = 0; i < kNItems; i++) {
        if (kItems[i].cat != g_cat) continue;
        Row r{i, 0, iniGet(kItems[i].sec, kItems[i].key)};
        if (r.val.empty()) r.val = kItems[i].def;
        g_rows.push_back(r);
    }
    g_rows.push_back({-1, 1, L""});
    g_rows.push_back({-1, 2, L""});
    g_sel = std::min(g_sel, static_cast<int>(g_rows.size()) - 1);
}

void flush(double t) {
    if (g_pending.empty()) return;
    bool ok = true;
    for (int i : g_pending) {
        std::wstring v;
        for (const Row& r : g_rows)
            if (r.item == i) v = r.val;
        if (v.empty()) continue;
        ok = iniSet(kItems[i].sec, kItems[i].key, v.c_str()) && ok;
    }
    g_pending.clear();
    g_lastWrite = t;
    if (!ok) {
        say(TR("menu.no_write", "SpeedForce.ini could not be written."), t, 4);
        log("menu: the INI could not be written");
    }
    app::applyIni();
    g_note++;
}
// The steering profiles (0.12.0): choosing one writes its values into the rows below it; a value changed by hand makes it
// the player's own.
const struct { const wchar_t *key, *v[3]; } kProfile[] = {
    {L"steer_rate", {L"90", L"100", L"120"}},    {L"steer_at_slow", {L"1.5", L"1.5", L"1.6"}}, {L"steer_at_max", {L"0.6", L"0.75", L"0.95"}},
    {L"pad_steer_dead", {L"7", L"4", L"2"}},     {L"stick_deadzone", {L"0.10", L"0.08", L"0.06"}}, {L"pad_steer_curve", {L"1.5", L"1.3", L"1.0"}},
    {L"stick_smooth", {L"0.06", L"0.04", L"0.01"}}, {L"steer_ramp", {L"0.20", L"0.15", L"0.05"}}, {L"turn_ease", {L"8", L"10", L"14"}}};
void changed(int row, double t);
void queueRow(int row) {
    const int i = g_rows[row].item;
    if (std::find(g_pending.begin(), g_pending.end(), i) == g_pending.end()) g_pending.push_back(i);
}
void profileRows(int row) {
    const Item& it = kItems[g_rows[row].item];
    if (!sameText(it.sec, L"steering")) return;
    if (sameText(it.key, L"profile")) {
        const int p = static_cast<int>(num(g_rows[row].val));
        if (p < 1 || p > 3) return;
        for (size_t r = 0; r < g_rows.size(); r++) {
            if (g_rows[r].item < 0 || !sameText(kItems[g_rows[r].item].sec, L"steering")) continue;
            for (const auto& k : kProfile)
                if (sameText(kItems[g_rows[r].item].key, k.key)) g_rows[r].val = k.v[p - 1], queueRow(static_cast<int>(r));
        }
        return;
    }
    for (const auto& k : kProfile)
        if (sameText(it.key, k.key))
            for (size_t r = 0; r < g_rows.size(); r++)
                if (g_rows[r].item >= 0 && sameText(kItems[g_rows[r].item].key, L"profile") && num(g_rows[r].val) != 0) g_rows[r].val = L"0", queueRow(static_cast<int>(r));
}
void changed(int row, double t) {
    profileRows(row);
    const int i = g_rows[row].item;
    if (std::find(g_pending.begin(), g_pending.end(), i) == g_pending.end()) g_pending.push_back(i);
    if (t - g_lastWrite > 0.12) flush(t);
}
void setValue(int row, const std::wstring& v, double t) {
    if (g_rows[row].val == v) return;
    g_rows[row].val = v;
    changed(row, t);
}
void takeBinding(int row, const std::wstring& v, double t);
void openWheel(int row, double t, const std::wstring& before);
bool isColour(const Item& it) { return it.kind == 'C' && sameText(it.sec, L"effects") && (sameText(it.key, L"color") || sameText(it.key, L"trail_color")); }
int wheelRowOf(int row);
void step(int row, int dir, double t, float mult = 1.f) {
    Row& r = g_rows[row];
    if (r.item < 0) return;
    const Item& it = kItems[r.item];
    if (it.kind == 'B') return setValue(row, num(r.val) != 0 ? L"0" : L"1", t);
    if (it.kind == 'C' || it.kind == 'L') {
        const auto c = choices(it);
        if (c.empty()) return;
        const int n = static_cast<int>(c.size());
        const std::wstring v = c[((choiceIndex(c, r.val) + dir) % n + n) % n].value;
        setValue(row, v, t);
        if (isColour(it) && sameText(v, L"custom")) openWheel(wheelRowOf(row), t, L"custom");
        return;
    }
    if (it.kind == 'W') return openWheel(row, t, L"");
    if (binds(it)) return takeBinding(row, dir < 0 ? L"None" : it.def, t);
    if (it.kind == 'F') {
        float v = num(r.val) + dir * it.step * mult;
        v = std::round(v / it.step) * it.step;
        v = clampf(v, it.lo, it.hi);
        return setValue(row, fmt(v, it.dec), t);
    }
}
void toDefault(int row, double t) {
    if (g_rows[row].item < 0) return;
    const Item& it = kItems[g_rows[row].item];
    binds(it) ? takeBinding(row, it.def, t) : setValue(row, it.def, t);
}
void resetAll(bool everything, double t) {
    flush(t);
    g_justReset.clear();
    for (int i = 0; i < kNItems; i++) {
        if (!everything && kItems[i].cat != g_cat) continue;
        const std::wstring v = iniGet(kItems[i].sec, kItems[i].key);
        if (isDefault(kItems[i], v.empty() ? kItems[i].def : v)) continue;
        iniSet(kItems[i].sec, kItems[i].key, kItems[i].def);
        g_justReset.push_back(i);
    }
    int left = 0;  // read again: what the file has now is what counts
    for (int i = 0; i < kNItems; i++) {
        if (!everything && kItems[i].cat != g_cat) continue;
        const std::wstring v = iniGet(kItems[i].sec, kItems[i].key);
        if (!isDefault(kItems[i], v.empty() ? kItems[i].def : v)) left++;
    }
    const int n = static_cast<int>(g_justReset.size());
    log("menu: %s to the defaults, %d values changed, %d could not be", everything ? "everything" : "the category", n, left);
    // (said in the language of the question: with the values the language may go back too)
    wchar_t b[200];
    g_doneBad = left > 0;
    g_doneTitle = left ? TR("menu.done_bad", "Not everything reset") : TR("menu.done", "Reset");
    if (left) swprintf(b, 200, TR("menu.done_left", "%d values could not be written into SpeedForce.ini."), left);
    else if (!n) wcsncpy_s(b, TR("menu.done_none", "Everything here was at its default already."), _TRUNCATE);
    else if (everything) swprintf(b, 200, TR("menu.done_all", "All categories: %d values are back at their default and saved."), n);
    else swprintf(b, 200, TR("menu.done_cat", "%ls: %d values are back at their default and saved."), catOf(g_cat), n);
    g_doneText = b;
    app::applyIni();
    g_note++;
    buildRows();
    g_doneAt = now();
}
void answer(bool yes, double t) {
    const int what = g_ask;
    g_ask = 0;
    if (yes) return resetAll(what == 2, t);
    log("menu: not set back");
    say(TR("menu.ask_no_done", "Nothing was changed."), t);
}
void askKeys(unsigned edge, double t) {
    if (edge & (nLeft | nRight | nUp | nDown | nPrev | nNext)) g_askYes = edge & (nLeft | nPrev | nUp) ? false : true, g_cursor = false;
    if (edge & nBack) return answer(false, t);
    if (edge & nOk) answer(g_askYes, t);
}

// ---- the colour wheel: hue round it, strength outwards, the brightness on a bar under it
int rowOfKey(const wchar_t* key) {
    for (size_t r = 0; r < g_rows.size(); r++)
        if (g_rows[r].item >= 0 && sameText(kItems[g_rows[r].item].sec, L"effects") && sameText(kItems[g_rows[r].item].key, key)) return static_cast<int>(r);
    return -1;
}
int wheelRowOf(int row) { return rowOfKey(sameText(kItems[g_rows[row].item].key, L"trail_color") ? L"trail_custom_color" : L"custom_color"); }
int choiceRowOf(int row) { return rowOfKey(sameText(kItems[g_rows[row].item].key, L"trail_custom_color") ? L"trail_color" : L"color"); }
std::wstring hexOf(uint32_t rgb) {
    wchar_t b[8];
    swprintf(b, 8, L"%06X", rgb & 0xFFFFFF);
    return b;
}
uint32_t wheelRgb() {
    const float s = std::min(1.f, std::sqrt(g_wx * g_wx + g_wy * g_wy));
    return tone::fromHsv(std::atan2(g_wy, g_wx) * 57.29578f, s < 0.02f ? 0.f : s, g_wv);
}
void wheelTo(uint32_t rgb) {
    float h, s, v;
    tone::toHsv(rgb, h, s, v);
    if (v > 0.001f) g_wx = s * std::cos(h / 57.29578f), g_wy = s * std::sin(h / 57.29578f);
    g_wv = v;
}
int wheelRow() {
    for (size_t r = 0; r < g_rows.size(); r++)
        if (g_rows[r].item == g_wheel) return static_cast<int>(r);
    return -1;
}
void wheelSet(double t) {  // what the wheel shows goes to work at once
    const int r = wheelRow();
    if (r >= 0) setValue(r, hexOf(wheelRgb()), t);
}
void openWheel(int row, double t, const std::wstring& before) {
    if (row < 0) return;
    const int c = choiceRowOf(row);
    g_wheel = g_rows[row].item;
    g_wOld = g_rows[row].val;
    g_wOldChoice = !before.empty() || c < 0 ? before : g_rows[c].val;
    uint32_t rgb = 0xFF8000;
    parseHex(g_wOld, rgb);
    g_wx = g_wy = 0;
    wheelTo(rgb);
    g_hexOn = false, g_wDrag = 0, g_letGo = true, g_wheelT = t, g_doneAt = -10;
    if (c >= 0) setValue(c, L"custom", t);
    log("menu: the colour wheel for %ls, %ls", kItems[g_wheel].key, g_wOld.c_str());
}
void closeWheel(bool take, double t) {
    const int r = wheelRow(), c = r >= 0 ? choiceRowOf(r) : -1;
    if (r >= 0 && !take) setValue(r, g_wOld, t);
    if (c >= 0 && !take && !g_wOldChoice.empty()) setValue(c, g_wOldChoice, t);
    flush(t);
    log("menu: the colour wheel %s: %ls", take ? "taken" : "left", r >= 0 ? g_rows[r].val.c_str() : L"-");
    g_wheel = -1, g_hexOn = false, g_wDrag = 0;
    g_navPrev = ~0u;
}
void hexKey(int vk) {
    if (!g_hexOn) {
        if (vk == 'H') g_hexOn = true, g_hex.clear();
        return;
    }
    const int d = vk >= '0' && vk <= '9' ? vk - '0' : vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9 ? vk - VK_NUMPAD0 : vk >= 'A' && vk <= 'F' ? vk - 'A' + 10 : -1;
    if (d >= 0 && g_hex.size() < 6) g_hex += static_cast<wchar_t>(d < 10 ? L'0' + d : L'A' + d - 10);
    else if (vk == VK_BACK && !g_hex.empty()) g_hex.pop_back();
    else if (vk == VK_RETURN || vk == VK_ESCAPE) g_hexOn = false, g_letGo = true;  // (the key isn't also the wheel's)
    uint32_t rgb;
    if (g_hex.size() == 6 && g_hexOn && parseHex(g_hex, rgb)) wheelTo(rgb), wheelSet(now()), g_hexOn = false, g_letGo = true;
}
void wheelKeys(unsigned edge, float dt, double t) {
    if (g_hexOn) return;
    float sx, sy;
    bind::leftStick(sx, sy);
    const uint32_t b = bind::down() | bind::went() | g_testPad;
    g_testPad = 0;
    const auto key = [](int a, int b2) { return keyHeld(a) || keyHeld(b2); };
    if (key(VK_RIGHT, 'D')) sx = 0.75f;
    if (key(VK_LEFT, 'A')) sx = -0.75f;
    if (key(VK_UP, 'W')) sy = 0.75f;
    if (key(VK_DOWN, 'S')) sy = -0.75f;
    bool moved = false;
    const float m = std::sqrt(sx * sx + sy * sy);
    if (m > 0.18f) {  // the stick pushes the point about; slowly when it is only touched
        const float k = std::min(1.f, (m - 0.18f) / 0.8f), v = (0.15f + 1.25f * k * k) * dt / m;
        g_wx += sx * v, g_wy += sy * v;
        const float r = std::sqrt(g_wx * g_wx + g_wy * g_wy);
        if (r > 1.f) g_wx /= r, g_wy /= r;
        moved = true;
    }
    float d = 0;
    if ((b & (bind::kUp | bind::kRight | bind::kRB | bind::kRT)) || key('E', VK_PRIOR) || key(VK_ADD, VK_OEM_PLUS)) d += 1;
    if ((b & (bind::kDown | bind::kLeft | bind::kLB | bind::kLT)) || key('Q', VK_NEXT) || key(VK_SUBTRACT, VK_OEM_MINUS)) d -= 1;
    if (d != 0) g_wv = clampf(g_wv + d * 0.55f * dt, 0.f, 1.f), moved = true;
    if (moved) g_cursor = false, wheelSet(t);
    if (edge & nDef) {
        uint32_t rgb = 0xFF8000;
        parseHex(kItems[g_wheel].def, rgb);
        wheelTo(rgb), wheelSet(t);
    }
    if (edge & nBack) return closeWheel(false, t);
    if (edge & nOk) closeWheel(true, t);
}
bool g_probeWheel = false;
bool g_testMouse = false;  // tests: the pointer counts with the game in the background too
void wheelMouse(const gfx::WheelLayout& w, int down, int right, int turn, double t) {
    if (g_letGo) return;
    if (right > 0) return closeWheel(false, t);
    if (turn) g_wv = clampf(g_wv + turn * 0.04f, 0.f, 1.f), wheelSet(t);
    if (!g_cursor) return;
    const float x = (g_cx - w.cx) / w.r, y = (w.cy - g_cy) / w.r;
    const auto in = [&](float x0, float y0, float ww, float hh) { return g_cx >= x0 && g_cx < x0 + ww && g_cy >= y0 && g_cy < y0 + hh; };
    if (down > 0) {
        g_wDrag = x * x + y * y <= 1.08f ? 1 : in(w.bx - 0.05f * w.bw, w.by - w.bh, w.bw * 1.1f, w.bh * 3) ? 2 : 0;
        if (g_wDrag) g_hexOn = false;
        else if (in(w.hx, w.hy, w.hw, w.hh)) g_hexOn = !g_hexOn, g_hex.clear();
        else if (in(w.okX, w.btnY, w.btnW, w.btnH)) return closeWheel(true, t);
        else if (in(w.noX, w.btnY, w.btnW, w.btnH)) return closeWheel(false, t);
    }
    if (g_wDrag == 1) {
        const float r = std::max(1.f, std::sqrt(x * x + y * y));
        g_wx = x / r, g_wy = y / r;
        wheelSet(t);
    } else if (g_wDrag == 2) {
        g_wv = clampf((g_cx - w.bx) / w.bw, 0.f, 1.f);
        wheelSet(t);
    }
    if (!g_mHeld) g_wDrag = 0;
}

void setCat(int c) {
    g_cat = (c % kNCats + kNCats) % kNCats;
    g_sel = g_top = 0;
    g_capture = false;
    buildRows();
}
void open(double t) {
    if (g_open) return;
    if (!gfx::running()) {  // nothing could show it, and it would hold the keys
        notify("%s", TRA("msg.no_overlay", "the settings menu needs the effects window ([effects] overlay = 1)"));
        return;
    }
    g_open = true;
    g_openA = true;
    g_openedAt = t;
    g_capture = false;
    g_cursor = false;
    g_drag = -1;
    g_ask = 0, g_wheel = -1, g_doneAt = -10;
    g_navPrev = ~0u;  // whatever is held now doesn't count
    g_mdx = g_mdy = g_mDown = g_mRight = g_mWheel = 0;
    buildRows();
    log("menu: opened (%ls), pad: %s", kCats[g_cat], bind::source());
}
void shut(double t) {
    if (!g_open) return;
    flush(t);
    g_ask = 0, g_wheel = -1, g_hexOn = false;
    g_open = false;
    g_openA = false;
    g_capture = false;
    g_closedAt = t;
    log("menu: closed");
}

void activate(int row, double t) {
    Row& r = g_rows[row];
    if (r.action) {
        g_ask = r.action, g_askYes = false, g_askAt = t, g_letGo = true;
        g_doneAt = -10;
        return;
    }
    const Item& it = kItems[r.item];
    if (binds(it)) {
        g_capture = true;
        g_captureAt = g_capSince = t;
        g_capOld = bind::down() | bind::went(), g_capAll = 0;
        g_capHold = 0, g_capDone = false, g_capMouse = 0;
        g_msgUntil = 0;
        return;
    }
    if (it.kind == 'W') return openWheel(row, t, L"");
    if (isColour(it) && sameText(r.val, L"custom")) return openWheel(wheelRowOf(row), t, L"custom");
    step(row, 1, t);
}

bool reservedKey(int vk) {
    return (vk >= VK_F1 && vk <= VK_F12) || vk == VK_PAUSE || vk == VK_INSERT || vk == VK_LWIN || vk == VK_RWIN || vk == VK_SNAPSHOT || vk == VK_ESCAPE;
}
int buttons(uint32_t m) {
    int n = 0;
    for (; m; m &= m - 1) n++;
    return n;
}
// what an action is called, wherever it stands in the menu
const wchar_t* nameOf(bind::Act a) {
    for (const Item& i : kItems)
        if (binds(i) && actOf(i) == a) return labelOf(i);
    return bind::iniName(a);
}
// Why an action can't have these (nullptr: it can)
const wchar_t* trouble(bind::Act a, uint32_t m) {
    if (m & (bind::kStart | bind::kBack)) return TR("bind.start_back", "Start/Options and Back/Share open the game's pause menu and map. Please take another button.");
    if (buttons(m) > 3) return TR("bind.too_many", "At most three buttons together.");
    if (a == bind::Menu && buttons(m) < 2) return TR("bind.menu_two", "For the menu please hold two or three buttons together: one alone always does something in the game.");
    if (a == bind::Wheel && buttons(m) != 1) return TR("bind.wheel_one", "This has to be the one button that opens the game's own weapon wheel.");
    return nullptr;
}
const wchar_t* trouble(bind::Act a, const bind::Keys& k) {
    if (reservedKey(k.key) || reservedKey(k.hold)) return TR("bind.reserved", "This key belongs to VODKA, ViceHook or another mod. Please take another one.");
    if (k.key == 'W' || k.key == 'A' || k.key == 'S' || k.key == 'D') return TR("bind.wasd", "W, A, S and D are for running. Please take another key.");
    if (a == bind::Menu && k.key >= VK_LBUTTON && k.key <= VK_XBUTTON2 && !k.hold) return TR("bind.menu_mouse", "The menu needs a key, not a mouse button.");
    return nullptr;
}
// which other action has the same: said, and marked in the list; it is not refused
std::wstring clashText(const Item& it, const std::wstring& v) {
    const bind::Act a = actOf(it);
    if (a == bind::kNone) return L"";
    bind::Act b = bind::kNone;
    if (it.kind == 'P') {
        uint32_t m = 0;
        if (bind::parsePad(v, m)) b = bind::clash(a, m);
    } else {
        bind::Keys k;
        if (bind::parseKeys(v, k)) b = bind::clash(a, k);
    }
    if (b == bind::kNone) return L"";
    wchar_t t[200];
    swprintf(t, 200, TR("bind.clash", "Taken twice: \u201C%ls\u201D has the same."), nameOf(b));
    return t;
}
void takeBinding(int row, const std::wstring& v, double t) {
    const Item& it = kItems[g_rows[row].item];
    const bind::Act a = actOf(it);
    const wchar_t* why = nullptr;
    if (it.kind == 'P') {
        uint32_t m = 0;
        bind::parsePad(v, m);
        if (m) why = trouble(a, m);
        if (!m && a == bind::Menu && !bind::of(a).keys.key) why = TR("bind.no_way_in", "Then nothing would open this menu any more.");
    } else {
        bind::Keys k;
        bind::parseKeys(v, k);
        if (k.key) why = trouble(a, k);
        if (!k.key && a == bind::Menu && !bind::of(a).pad) why = TR("bind.no_way_in", "Then nothing would open this menu any more.");
    }
    if (why) {
        log("menu: [%ls] %ls = %ls refused", it.sec, it.key, v.c_str());
        return say(why, t, 5);
    }
    setValue(row, v, t);
    flush(t);
    const std::wstring also = clashText(it, v);
    if (!also.empty()) say(also.c_str(), t, 5);
    log("menu: [%ls] %ls = %ls%s", it.sec, it.key, v.c_str(), also.empty() ? "" : " (taken twice)");
}

void keepVisible() {
    const int n = static_cast<int>(g_rows.size());
    g_sel = std::max(0, std::min(n - 1, g_sel));
    if (g_sel < g_top) g_top = g_sel;
    if (g_sel >= g_top + gfx::kMenuRows) g_top = g_sel - gfx::kMenuRows + 1;
    g_top = std::max(0, std::min(std::max(0, n - gfx::kMenuRows), g_top));
}

void publish(double t) {
    gfx::MenuView v;
    v.open = g_open;
    if (g_open) {
        v.cat = g_cat, v.nCats = kNCats;
        for (int i = 0; i < kNCats && i < gfx::kMenuCats; i++) wcsncpy_s(v.cats[i], catOf(i), _TRUNCATE);
        v.total = static_cast<int>(g_rows.size());
        v.top = g_top, v.sel = g_sel - g_top;
        v.nRows = std::min(gfx::kMenuRows, v.total - g_top);
        for (int i = 0; i < v.nRows; i++) {
            const Row& r = g_rows[g_top + i];
            gfx::MenuRow& o = v.rows[i];
            if (r.item < 0) {
                o.kind = 'A';
                wcsncpy_s(o.label, r.action == 1 ? TR("menu.reset_cat", "Set this category back to the defaults") : TR("menu.reset_all", "Set EVERYTHING back to the defaults"), _TRUNCATE);
                continue;
            }
            const Item& it = kItems[r.item];
            o.kind = it.kind == 'L' ? 'C' : it.kind;
            wcsncpy_s(o.label, labelOf(it), _TRUNCATE);
            o.clash = binds(it) && !clashText(it, r.val).empty();
            wcsncpy_s(o.value, shown(it, r.val).c_str(), _TRUNCATE);
            o.on = num(r.val) != 0;
            o.frac = it.kind == 'F' && it.hi > it.lo ? clampf((num(r.val) - it.lo) / (it.hi - it.lo), 0.f, 1.f) : 0.f;
            o.changed = !isDefault(it, r.val);
            if (it.kind == 'W') {
                o.hasSwatch = parseHex(r.val, o.swatch);
                const int c = choiceRowOf(g_top + i);
                o.on = c >= 0 && sameText(g_rows[c].val, L"custom");
            } else if (isColour(it)) {
                uint32_t own = 0;
                const int c = wheelRowOf(g_top + i), k = c >= 0 ? choiceIndex(choices(it), r.val) - (sameText(it.key, L"trail_color") ? 1 : 0) : -1;
                if (c >= 0) parseHex(g_rows[c].val, own);
                o.hasSwatch = k >= 0, o.swatch = tone::shown(k, own);
            }
            if (t - g_doneAt < kDone && std::find(g_justReset.begin(), g_justReset.end(), r.item) != g_justReset.end())
                o.glow = clampf(static_cast<float>((kDone - (t - g_doneAt)) / 1.2), 0.f, 1.f);
        }
        if (g_ask) {
            v.ask = g_ask, v.askYes = g_askYes;
            wcsncpy_s(v.askTitle, TR("menu.ask", "Really reset?"), _TRUNCATE);
            wchar_t b[200];
            if (g_ask == 1) swprintf(b, 200, TR("menu.ask_cat", "All values of \u201C%ls\u201D go back to how the mod is shipped."), catOf(g_cat));
            else wcsncpy_s(b, TR("menu.ask_all", "ALL values of ALL categories go back to how the mod is shipped, the buttons too."), _TRUNCATE);
            std::wstring text = b;
            if ((g_ask == 2 || g_cat == 0) && !sameText(iniGet(L"general", L"language"), L"en") && !iniGet(L"general", L"language").empty()) text += std::wstring(L" ") + TR("menu.ask_language", "The language becomes English again.");
            wcsncpy_s(v.askText, text.c_str(), _TRUNCATE);
        }
        if (const double a = t - g_doneAt; a >= 0 && a < kDone) {
            v.done = clampf(static_cast<float>(std::min(a / 0.12, (kDone - a) / 0.45)), 0.f, 1.f);
            v.doneBad = g_doneBad;
            wcsncpy_s(v.doneTitle, g_doneTitle.c_str(), _TRUNCATE), wcsncpy_s(v.doneText, g_doneText.c_str(), _TRUNCATE);
        }
        if (g_wheel >= 0) {
            v.wheel = true, v.wx = g_wx, v.wy = g_wy, v.wv = g_wv, v.wheelRgb = wheelRgb(), v.hexOn = g_hexOn;
            wcsncpy_s(v.wheelTitle, labelOf(kItems[g_wheel]), _TRUNCATE);
            wcsncpy_s(v.hex, (L"#" + (g_hexOn ? g_hex : hexOf(wheelRgb()))).c_str(), _TRUNCATE);
        }
        const Row& s = g_rows[g_sel];
        std::wstring help;
        if (t < g_msgUntil) help = g_msg;
        else if (s.action == 1) help = TR("menu.reset_cat.help", "All values of this category as the mod is shipped. Asks before it does it.");
        else if (s.action == 2) help = TR("menu.reset_all.help", "All values of all categories of this menu. Asks before it does it.");
        else {
            const Item& it = kItems[s.item];
            help = helpOf(it);
            if (g_capture) help = it.kind == 'K' ? TR("bind.ask_key", "Press the new key, or hold one and press another (Shift + X, left mouse + 1). Esc: leave it as it is.")
                                                 : TR("bind.ask_pad", "Press the new button on the controller, or up to three together, then let go. Esc or 8 seconds without a press: leave it as it is.");
            else if (binds(it)) {
                const std::wstring also = clashText(it, s.val);
                help = (also.empty() ? help : also) + (help.empty() && also.empty() ? L"" : L"  ") + TR("bind.how", "Enter/A: set anew   \u2190 nothing   \u2192 default") + L" (" + shown(it, it.def) + L")";
            } else if (!isDefault(it, s.val)) help += (help.empty() ? L"" : L"  ") + (L"(" + std::wstring(TR("menu.default", "Default:")) + L" " + shown(it, it.def) + L")");
        }
        wcsncpy_s(v.help, help.c_str(), _TRUNCATE);
        wcsncpy_s(v.hint, TR("menu.hint", "\u2191\u2193 choose   \u2190\u2192 change   Q/E \u00B7 LB/RB category   Del \u00B7 X/Square default   Esc \u00B7 B/Circle close   Mouse: click, drag, wheel"), _TRUNCATE);
        v.capturing = g_capture;
        v.cursor = g_cursor;
        v.cx = g_cx, v.cy = g_cy;
    }
    v.scale = cfg.menuScale;
    v.note = g_note;
    gfx::setMenu(v);
    g_sentClosed = !g_open;
}

// the mouse: the pointer, what it is over, clicks, dragging a slider, the wheel
void mouseTick(double t) {
    const int dx = g_mdx.exchange(0), dy = g_mdy.exchange(0), down = g_mDown.exchange(0), right = g_mRight.exchange(0), wheel = g_mWheel.exchange(0);
    int w = 0, h = 0;
    gfx::size(w, h);
    if (!cfg.menuMouse || w < 64 || h < 64 || (!gameInFront() && !g_testMouse) || t - g_openedAt < 0.25) return;
    const gfx::MenuLayout l = gfx::menuLayout(w, h, cfg.menuScale);
    if (dx || dy) {
        if (!g_cursor) g_cx = l.rowX + l.rowW * 0.5f, g_cy = l.rowY + (g_sel - g_top + 0.5f) * l.rowH;
        g_cursor = true;
        g_cx = clampf(g_cx + dx * cfg.menuMouseSpeed, 0.f, w - 1.f);
        g_cy = clampf(g_cy + dy * cfg.menuMouseSpeed, 0.f, h - 1.f);
    }
    if (g_capture) return;
    if (g_ask) {
        const gfx::AskLayout a = gfx::askLayout(l);
        const bool in = g_cursor && g_cy >= a.by && g_cy < a.by + a.bh, no = in && g_cx >= a.noX && g_cx < a.noX + a.bw, yes = in && g_cx >= a.yesX && g_cx < a.yesX + a.bw;
        if (g_letGo) return;
        if ((dx || dy) && (no || yes)) g_askYes = yes;
        if (right > 0) return answer(false, t);
        if (down > 0 && (no || yes)) return answer(yes, t);
        return;
    }
    if (g_wheel >= 0) {
        if (g_probeWheel) {  // tests: where the wheel's parts are, in fractions of the window
            const gfx::WheelLayout w = gfx::wheelLayout(l);
            int ww = 0, hh = 0;
            gfx::size(ww, hh);
            g_probeWheel = false;
            log("menu: wheel at %.4f %.4f r %.4f %.4f, brightness %.4f..%.4f %.4f, hex %.4f %.4f, ok %.4f %.4f, cancel %.4f", w.cx / ww, w.cy / hh, w.r / ww, w.r / hh, w.bx / ww, (w.bx + w.bw) / ww,
                (w.by + w.bh / 2) / hh, (w.hx + w.hw / 4) / ww, (w.hy + w.hh / 2) / hh, (w.okX + w.btnW / 2) / ww, (w.btnY + w.btnH / 2) / hh, (w.noX + w.btnW / 2) / ww);
        }
        return wheelMouse(gfx::wheelLayout(l), down, right, wheel, t);
    }
    if (right > 0) return shut(t);
    if (wheel) {
        g_sel -= wheel;
        keepVisible();
    }
    if (!g_cursor) return;
    const int n = static_cast<int>(g_rows.size());
    int overRow = -1, overCat = -1;
    if (g_cx >= l.rowX && g_cx < l.rowX + l.rowW && g_cy >= l.rowY) {
        const int i = static_cast<int>((g_cy - l.rowY) / l.rowH);
        if (i < gfx::kMenuRows && g_top + i < n) overRow = g_top + i;
    }
    if (g_cx >= l.catX && g_cx < l.catX + l.catW && g_cy >= l.catY) {
        const int i = static_cast<int>((g_cy - l.catY) / l.catH);
        if (i < kNCats) overCat = i;
    }
    const float trackW = 150 * l.u;
    const auto slide = [&](int row) {
        const Item& it = kItems[g_rows[row].item];
        const float k = clampf((g_cx - l.ctlX) / trackW, 0.f, 1.f);
        float v = it.lo + k * (it.hi - it.lo);
        v = clampf(std::round(v / it.step) * it.step, it.lo, it.hi);
        setValue(row, fmt(v, it.dec), t);
    };
    if (g_drag >= 0) {
        if (g_mHeld && g_drag < n && g_rows[g_drag].item >= 0) slide(g_drag);
        else g_drag = -1;
    }
    if ((dx || dy) && overRow >= 0 && g_drag < 0) g_sel = overRow;
    if (down > 0) {
        if (overCat >= 0) return setCat(overCat);
        if (overRow < 0) return;
        g_sel = overRow;
        const Row& r = g_rows[overRow];
        if (r.item < 0) return activate(overRow, t);
        const Item& it = kItems[r.item];
        if (isColour(it) && sameText(r.val, L"custom") && g_cx > l.ctlX + 40 * l.u && g_cx < l.ctlX + l.ctlW - 40 * l.u) {
            activate(overRow, t);  // on the colour itself, not on the arrows: the wheel
        } else if (it.kind == 'F') {
            if (g_cx >= l.ctlX - 8 * l.u && g_cx <= l.ctlX + trackW + 8 * l.u) g_drag = overRow, slide(overRow);
        } else if (it.kind == 'C' || it.kind == 'L') {
            step(overRow, g_cx >= l.ctlX && g_cx < l.ctlX + l.ctlW * 0.5f ? -1 : 1, t);
        } else {
            activate(overRow, t);
        }
    }
}

unsigned readNav() {
    float sx, sy;
    bind::leftStick(sx, sy);
    const uint32_t b = bind::down() | bind::went();
    unsigned n = 0;
    if ((b & bind::kUp) || sy > 0.6f) n |= nUp;
    if ((b & bind::kDown) || sy < -0.6f) n |= nDown;
    if ((b & bind::kLeft) || sx < -0.6f) n |= nLeft;
    if ((b & bind::kRight) || sx > 0.6f) n |= nRight;
    if (b & bind::kA) n |= nOk;
    if (b & bind::kB) n |= nBack;
    if (b & bind::kLB) n |= nPrev;
    if (b & bind::kRB) n |= nNext;
    if (b & bind::kX) n |= nDef;
    if (keyHeld(VK_UP) || keyHeld('W')) n |= nUp;
    if (keyHeld(VK_DOWN) || keyHeld('S')) n |= nDown;
    if (keyHeld(VK_LEFT) || keyHeld('A')) n |= nLeft;
    if (keyHeld(VK_RIGHT) || keyHeld('D')) n |= nRight;
    if (keyHeld(VK_RETURN) || keyHeld(VK_SPACE)) n |= nOk;
    if (keyHeld(VK_ESCAPE) || keyHeld(VK_BACK)) n |= nBack;
    if (keyHeld('Q') || keyHeld(VK_PRIOR)) n |= nPrev;
    if (keyHeld('E') || keyHeld(VK_NEXT) || keyHeld(VK_TAB)) n |= nNext;
    if (keyHeld(VK_DELETE) || keyHeld('R')) n |= nDef;
    return n;
}

void act(unsigned fire, double t, float mult) {
    if (fire & (nUp | nDown | nPrev | nNext)) g_cursor = false, g_doneAt = -10;
    if (fire & nUp) g_sel = g_sel > 0 ? g_sel - 1 : static_cast<int>(g_rows.size()) - 1;
    if (fire & nDown) g_sel = g_sel + 1 < static_cast<int>(g_rows.size()) ? g_sel + 1 : 0;
    if (fire & nPrev) setCat(g_cat - 1);
    if (fire & nNext) setCat(g_cat + 1);
    if (fire & nLeft) step(g_sel, -1, t, mult);
    if (fire & nRight) step(g_sel, 1, t, mult);
    if (fire & nOk) activate(g_sel, t);
    if (fire & nDef) toDefault(g_sel, t);
    if (fire & nBack) shut(t);
    keepVisible();
}
}  // namespace

std::wstring buttonsOf(int act) {
    const bind::Binding& b = bind::of(static_cast<bind::Act>(act));
    std::wstring s = b.pad ? shownPad(bind::padText(b.pad)) : L"";
    if (b.keys.key) s += (s.empty() ? L"" : L" / ") + shownKeys(bind::keysText(b.keys));
    return s;
}
std::string buttonsUtf8(int act) {
    const std::wstring s = buttonsOf(act);
    std::string o(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), o.data(), static_cast<int>(o.size()), nullptr, nullptr);
    return o;
}
bool range(const wchar_t* sec, const wchar_t* key, float& lo, float& hi) {
    for (const Item& i : kItems)
        if (i.kind == 'F' && sameText(i.sec, sec) && sameText(i.key, key)) return lo = i.lo, hi = i.hi, true;
    return false;
}
bool isOpen() { return g_open; }
bool blocking() { return g_open || now() - g_closedAt < 0.35; }
void close() { shut(now()); }

void mouse(WPARAM w, LPARAM l) {
    if (!g_openA.load()) return;
    const MSLLHOOKSTRUCT* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(l);
    if (w == WM_MOUSEMOVE) {
        POINT c;
        if (GetCursorPos(&c)) g_mdx += m->pt.x - c.x, g_mdy += m->pt.y - c.y;
    } else if (w == WM_LBUTTONDOWN) {
        g_mDown++, g_capMouse = VK_LBUTTON;
        g_mHeld = true;
    } else if (w == WM_LBUTTONUP) {
        g_mHeld = false, g_capMouse = -VK_LBUTTON;
    } else if (w == WM_RBUTTONDOWN) {
        g_mRight++, g_capMouse = VK_RBUTTON;
    } else if (w == WM_RBUTTONUP) {
        g_capMouse = -VK_RBUTTON;
    } else if (w == WM_MBUTTONDOWN || w == WM_MBUTTONUP) {
        g_capMouse = w == WM_MBUTTONDOWN ? VK_MBUTTON : -VK_MBUTTON;
    } else if (w == WM_XBUTTONDOWN || w == WM_XBUTTONUP) {
        const int vk = HIWORD(m->mouseData) == 1 ? VK_XBUTTON1 : VK_XBUTTON2;
        g_capMouse = w == WM_XBUTTONDOWN ? vk : -vk;
    } else if (w == WM_MOUSEWHEEL) {
        g_mWheel += static_cast<short>(HIWORD(m->mouseData)) / WHEEL_DELTA;
    }
}

// The keyboard's answer while a key is asked for: one key; or one that is held and another (Shift + X). What may be the held
// one (Shift, Ctrl, Alt, a mouse button) counts alone only when it is let go again.
int plain(int vk) {
    return vk == VK_LSHIFT || vk == VK_RSHIFT ? VK_SHIFT : vk == VK_LCONTROL || vk == VK_RCONTROL ? VK_CONTROL : vk == VK_LMENU || vk == VK_RMENU ? VK_MENU : vk;
}
void capKey(int vk, bool down) {
    if (!g_capture || g_capDone || kItems[g_rows[g_sel].item].kind != 'K') return;
    const int p = plain(vk);
    const bool holder = p == VK_SHIFT || p == VK_CONTROL || p == VK_MENU || (p >= VK_LBUTTON && p <= VK_XBUTTON2);
    if (down && g_capHold && p != g_capHold) g_capKeys = {g_capHold, p}, g_capDone = true;
    else if (down && holder) g_capHold = p;
    else if (down) g_capKeys = {0, p}, g_capDone = true;
    else if (g_capHold && p == g_capHold) {
        const bool left = vk == VK_CONTROL && (GetAsyncKeyState(VK_RCONTROL) & 0x8000) == 0;
        g_capKeys = {0, left ? VK_CONTROL : p}, g_capDone = true;
    }
}
bool onKey(DWORD key, bool wasDown, bool isUp) {
    if (!cfg.menuOn) return false;
    const int vk = static_cast<int>(key);
    if (vk >= 0xC3 && vk <= 0xDA) return false;  // the pad buttons ViceHook passes on as keys: read in the tick
    const bind::Keys& k = bind::of(bind::Menu).keys;
    const bool own = k.key && vk == k.key && (k.hold ? keyHeld(k.hold) : !keyHeld(VK_CONTROL) && !keyHeld(VK_MENU));
    if (!g_open) {
        if (own && !wasDown && !isUp) {
            open(now());
            return true;
        }
        return false;
    }
    if (g_capture) {
        if (vk == VK_ESCAPE) {
            if (!isUp) g_capture = false;
        } else if (!wasDown || isUp) capKey(vk, !isUp);
        g_navPrev = ~0u;
        return true;
    }
    if (g_wheel >= 0 && !g_letGo) {
        if (!isUp && (!wasDown || vk == VK_BACK)) hexKey(vk);
        return true;
    }
    if (isUp || wasDown) return true;
    if (own) shut(now());
    return true;  // every other key is read in the tick, by whether it is held
}

// The game gets none of these. When its own controls are the only way to the pad, two have to stay: the action of both sticks
// and the sprint tell that the sticks are held (see bind.cpp, gamePad).
void keepOff(bool byGame) {
    static const uint32_t both = joaat("INPUT_SPECIAL_ABILITY"), sprint = joaat("INPUT_SPRINT");
    for (int i = 0; i < g_nCtl; i++)
        if (!byGame || (g_ctl[i] != both && g_ctl[i] != sprint)) PAD::DISABLE_CONTROL_ACTION(0, g_ctl[i], TRUE);
}
bool tick(double t) {
    if (g_nCtl == 0) {
        static const char* const names[] = {"INPUT_MOVE_LR",      "INPUT_MOVE_UD",       "INPUT_SPRINT",         "INPUT_JUMP",          "INPUT_ENTER",
                                            "INPUT_ATTACK",       "INPUT_AIM",           "INPUT_DUCK",           "INPUT_MELEE_ATTACK",  "INPUT_SELECT_WEAPON",
                                            "INPUT_TOGGLE_HOLSTER", "INPUT_COVER",       "INPUT_RELOAD",         "INPUT_LOOK_LR",       "INPUT_LOOK_UD",
                                            "INPUT_PHONE",        "INPUT_CHARACTER_WHEEL", "INPUT_DETONATE",     "INPUT_CONTEXT",       "INPUT_TALK",
                                            "INPUT_LOOK_BEHIND",  "INPUT_SPECIAL_ABILITY", "INPUT_SPECIAL_ABILITY_SECONDARY", "INPUT_WEAPON_SPECIAL", "INPUT_WEAPON_SPECIAL_TWO",
                                            "INPUT_NEXT_CAMERA",    "INPUT_PLAYER_MENU",   "INPUT_CONTEXT_SECONDARY", "INPUT_SWITCH_SHOULDER",
                                            "INPUT_DROP_WEAPON",  "INPUT_TOGGLE_WEAPON_SCOPE", "INPUT_MELEE_ATTACK_LIGHT", "INPUT_MELEE_ATTACK_HEAVY", "INPUT_MELEE_BLOCK",
                                            "INPUT_QUICK_USE_ITEM", "INPUT_PICKUP"};
        for (const char* n : names) g_ctl[g_nCtl++] = joaat(n);
    }
    if (!cfg.menuOn) {
        if (g_open) shut(t);
        if (!g_sentClosed) publish(t);
        return false;
    }
    unsigned nav = readNav() | g_testNav;
    g_testNav = 0;
    // the pad: its button held for a moment opens and closes
    const bool byGame = bind::way() == 3;  // the pad comes through the game's controls only
    if (bind::padHeld(bind::Menu) && !g_capture) {
        if (g_holdSince == 0) g_holdSince = t, g_holdDone = false;
        // both are down: from here on the game gets neither of them (nor anything else of the pad until they are let go)
        if (!g_open && buttons(bind::of(bind::Menu).pad) > 1) keepOff(byGame);
        if (!g_holdDone && t - g_holdSince >= cfg.menuPadHold) {
            g_holdDone = true;
            if (g_open) shut(t);
            else open(t);
        }
    } else {
        g_holdSince = 0;
    }
    static bool lastBy = true;
    if (cfg.test && g_open && byGame != lastBy) log("menu: the pad's buttons are %s the game", byGame ? "left to" : "kept from");
    lastBy = byGame;
    // for a moment after it closed the keys that closed it are still down: the game doesn't get them yet
    if (g_open || t - g_closedAt < 0.35) {
        blockGameInput(VH_BLOCK_KEYBOARD | (byGame ? 0 : VH_BLOCK_PAD_NAV));  // (kept from the game, those buttons would not reach us either)
        keepOff(byGame);
    }
    if (!g_open) {
        g_navPrev = nav;
        if (!g_sentClosed) publish(t);
        return false;
    }
    if (g_capture) {
        const Item& it = kItems[g_rows[g_sel].item];
        const uint32_t now = bind::down() | bind::went() | g_testPad;
        g_testPad = 0;
        g_capOld &= now;
        const uint32_t held = now & ~g_capOld;
        if (const int m = g_capMouse.exchange(0)) capKey(m < 0 ? -m : m, m > 0);
        if (it.kind == 'K' && g_capDone) {
            g_capture = false;
            takeBinding(g_sel, bind::keysText(g_capKeys), t);
        } else if (it.kind == 'P' && (held & ~g_capAll)) {
            g_capAll |= held, g_capSince = t;
        } else if (it.kind == 'P' && g_capAll && !held) {  // let go: what was down together is the answer
            g_capture = false;
            takeBinding(g_sel, bind::padText(g_capAll), t);
        } else if (t - std::max(g_captureAt, g_capSince) > (it.kind == 'K' ? 12.0 : 8.0)) {
            g_capture = false;
        }
        if (!g_capture) g_holdSince = t, g_holdDone = true;
        g_navPrev = ~0u;  // the key that was taken doesn't also move the menu
    } else {
        g_capMouse = 0;
        const unsigned edge = nav & ~g_navPrev;
        unsigned fire = edge;
        float mult = 1.f;
        const unsigned dirs = nav & (nUp | nDown | nLeft | nRight);
        if (edge & (nUp | nDown | nLeft | nRight)) g_navSince = t, g_navNext = t + 0.38;
        else if (dirs && t >= g_navNext) {  // held: it repeats, and a slider goes faster the longer
            fire |= dirs;
            const double held = t - g_navSince;
            g_navNext = t + (held > 1.6 ? 0.035 : 0.085);
            if ((dirs & (nLeft | nRight)) && held > 3.0) mult = 3.f;
        }
        g_navPrev = nav;
        if (g_ask || g_wheel >= 0) {
            if (g_letGo && !nav && !g_mHeld) g_letGo = false;
            const float dt = clampf(static_cast<float>(t - g_wheelT), 0.f, 0.1f);
            g_wheelT = t;
            if (!g_letGo) g_ask ? askKeys(edge, t) : wheelKeys(edge, dt, t);
        } else if (fire) act(fire, t, mult);
        if (g_open) mouseTick(t);
        if (g_open && !g_pending.empty() && t - g_lastWrite > 0.12) flush(t);
    }
    if (g_open) keepVisible();
    publish(t);
    return g_open;
}

void onUnload() {
    if (g_open) shut(now());
    gfx::setMenu(gfx::MenuView{});
}

bool testCommand(const std::string& c, const char* word, const float* a, int n) {
    const double t = now();
    const std::string w = word ? word : "";
    if (c == "menu") {
        if (w == "open") open(t);
        else if (w == "close") shut(t);
        else if (w == "up") g_testNav = nUp;
        else if (w == "down") g_testNav = nDown;
        else if (w == "left") g_testNav = nLeft;
        else if (w == "right") g_testNav = nRight;
        else if (w == "ok") g_testNav = nOk;
        else if (w == "back") g_testNav = nBack;
        else if (w == "next") g_testNav = nNext;
        else if (w == "prev") g_testNav = nPrev;
        else if (w == "def") g_testNav = nDef;
        else if (w == "state" && g_open && (g_ask || g_wheel >= 0)) {
            log("menu: asks %d (yes %d), wheel %ls %.2f %.2f %.2f = %ls", g_ask, g_askYes, g_wheel >= 0 ? kItems[g_wheel].key : L"-", g_wx, g_wy, g_wv, g_wheel >= 0 ? hexOf(wheelRgb()).c_str() : L"-");
        } else if (w == "state") {
            if (!g_open) log("menu: closed");
            else if (g_rows[g_sel].item < 0) log("menu: %ls, row %d of %zu: reset %d", kCats[g_cat], g_sel, g_rows.size(), g_rows[g_sel].action);
            else {
                const Item& it = kItems[g_rows[g_sel].item];
                log("menu: %ls, row %d of %zu: [%ls] %ls = %ls (default %ls)%s", kCats[g_cat], g_sel, g_rows.size(), it.sec, it.key, g_rows[g_sel].val.c_str(), it.def,
                    g_capture ? ", waiting for a key" : "");
            }
        } else return false;
        return true;
    }
    if (!g_open) return false;
    if (c == "menuprobe") {  // every category: all its values to something else, the question, yes; then the file and the rows are read
        const int from = n >= 1 ? static_cast<int>(a[0]) : 0, to = n >= 1 ? from + 1 : kNCats + 1;
        for (int cat = from; cat < to; cat++) {
            const bool all = cat == kNCats;
            int put = 0, changed = 0, file = 0, rows = 0;
            for (const Item& i : kItems) {
                if (!all && i.cat != cat) continue;
                std::wstring v;
                if (i.kind == 'B') v = num(i.def) != 0 ? L"0" : L"1";
                else if (i.kind == 'F') v = fmt(num(i.def) + 2 * i.step <= i.hi ? num(i.def) + 2 * i.step : num(i.def) - 2 * i.step, i.dec);
                else if (i.kind == 'W') v = L"123456";
                else if (i.kind == 'C' || i.kind == 'L') {
                    const auto ch = choices(i);
                    v = ch[(choiceIndex(ch, i.def) + 1) % ch.size()].value;
                } else v = i.kind == 'P' ? (isDefault(i, L"None") ? L"LB+RB+A" : L"None") : (isDefault(i, L"None") ? L"K" : L"None");
                put++;
                iniSet(i.sec, i.key, v.c_str());
                if (!isDefault(i, iniGet(i.sec, i.key))) changed++;
                else log("menuprobe: [%ls] %ls = %ls could not be changed for the test", i.sec, i.key, v.c_str());
            }
            app::applyIni();
            setCat(all ? 0 : cat);
            g_sel = static_cast<int>(g_rows.size()) - (all ? 1 : 2);
            activate(g_sel, t);
            const bool asked = g_ask == (all ? 2 : 1) && !g_askYes;
            answer(true, t);
            for (const Item& i : kItems)
                if ((all || i.cat == cat) && !isDefault(i, iniGet(i.sec, i.key))) file++, log("menuprobe: [%ls] %ls is still %ls", i.sec, i.key, iniGet(i.sec, i.key).c_str());
            for (const Row& r : g_rows)
                if (r.item >= 0 && !isDefault(kItems[r.item], r.val)) rows++;
            log("menuprobe: %ls: %d values, %d changed for the test, asked %d, %zu set back, still wrong: %d in the file, %d in the rows; said: %ls", all ? L"everything" : kCats[cat], put,
                changed, asked, g_justReset.size(), file, rows, g_doneTitle.c_str());
        }
        return true;
    }
    if (c == "menuwheel") g_probeWheel = true;
    else if (c == "menucat" && n >= 1) setCat(static_cast<int>(a[0]));
    else if (c == "menurow" && n >= 1) g_sel = static_cast<int>(a[0]), keepVisible();
    else if (c == "menukey" && n >= 1) {  // menukey VK [VK2]: the second one while the first is held
        capKey(static_cast<int>(a[0]), true);
        if (n >= 2) capKey(static_cast<int>(a[1]), true);
        else capKey(static_cast<int>(a[0]), false);
    }
    else if (c == "menupad" && n >= 1) g_testPad = static_cast<uint32_t>(a[0]);
    else if (c == "menumouse" && n >= 1) {  // menumouse 1 down, 0 up, 2 right, 3 the wheel up, 4 down: by the very function the mouse hook calls
        MSLLHOOKSTRUCT m = {};
        const int k = static_cast<int>(a[0]);
        g_testMouse = true;
        if (k >= 3) m.mouseData = static_cast<DWORD>(MAKELONG(0, k == 3 ? WHEEL_DELTA : -WHEEL_DELTA));
        mouse(k == 1 ? WM_LBUTTONDOWN : k == 0 ? WM_LBUTTONUP : k == 2 ? WM_RBUTTONDOWN : WM_MOUSEWHEEL, reinterpret_cast<LPARAM>(&m));
    }
    else if (c == "menumove" && n >= 2) {  // the pointer to a place of the window (fractions), as if the mouse had moved there
        g_cursor = true;
        int ww = 0, hh = 0;
        gfx::size(ww, hh);
        g_cx = a[0] * (ww > 64 ? ww : 1920), g_cy = a[1] * (hh > 64 ? hh : 1080);
    } else return false;
    return true;
}
}  // namespace sf::menu
