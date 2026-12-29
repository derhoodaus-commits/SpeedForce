#include <algorithm>
#include "bind.h"
#include "common.h"
#include "lang.h"
#include "menu.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <vector>

namespace sf {
Config cfg;

namespace {
HMODULE g_module;
std::wstring g_dir;
FILE* g_log;
bool g_logDone = false;  // unloading: nobody opens it again
double g_lastFlush;

std::wstring g_otherIni;  // tests: read another file
std::wstring iniPath() { return g_otherIni.empty() ? dir() + L"SpeedForce.ini" : g_otherIni; }

std::wstring readStr(const wchar_t* sec, const wchar_t* key);
}  // namespace
bool parseHex(const std::wstring& s, uint32_t& rgb) {
    uint32_t v = 0;
    int n = 0;
    for (wchar_t c : s) {
        if (c == L'#' || c == L' ') continue;
        const int d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
        if (d < 0 || n >= 6) return false;
        v = v << 4 | static_cast<uint32_t>(d), n++;
    }
    if (n != 6) return false;
    return rgb = v, true;
}
namespace {
std::wstring readStr(const wchar_t* sec, const wchar_t* key) {
    wchar_t buf[256];
    GetPrivateProfileStringW(sec, key, L"", buf, 256, iniPath().c_str());
    std::wstring s = buf;
    const size_t semi = s.find(L';');  // comments after a value
    if (semi != std::wstring::npos) s = s.substr(0, semi);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t')) s.pop_back();
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t')) s.erase(s.begin());
    return s;
}
// A value nobody can read, or one far outside of what the menu offers, must not break anything: the usual one stays, and
// the log says so. (A comma counts as a point.)
void odd(const wchar_t* sec, const wchar_t* key, const std::wstring& s, const char* what) {
    static std::vector<std::wstring> said;
    const std::wstring id = std::wstring(sec) + L"/" + key + L"=" + s;
    if (std::find(said.begin(), said.end(), id) != said.end()) return;
    said.push_back(id);
    log("config: [%ls] %ls = %ls: %s", sec, key, s.c_str(), what);
}
bool number(std::wstring s, double& v) {
    for (wchar_t& c : s)
        if (c == L',') c = L'.';
    wchar_t* end = nullptr;
    v = wcstod(s.c_str(), &end);
    return end != s.c_str() && *end == 0 && std::isfinite(v) && std::fabs(v) < 1e9;
}
void readF(const wchar_t* sec, const wchar_t* key, float& v) {
    const std::wstring s = readStr(sec, key);
    if (s.empty()) return;
    double d;
    if (!number(s, d)) return odd(sec, key, s, "not a number, the usual value stays");
    float lo, hi;
    if (menu::range(sec, key, lo, hi) && (d < lo - 1e-4 || d > hi + 1e-4)) {
        odd(sec, key, s, "outside of its range, the nearest value in it is taken");
        d = d < lo ? lo : hi;
    }
    v = static_cast<float>(d);
}
void readI(const wchar_t* sec, const wchar_t* key, int& v) {
    const std::wstring s = readStr(sec, key);
    if (s.empty()) return;
    double d;
    if (!number(s, d)) return odd(sec, key, s, "not a number, the usual value stays");
    v = static_cast<int>(d);
}
void readB(const wchar_t* sec, const wchar_t* key, bool& v) {
    const std::wstring s = readStr(sec, key);
    if (s.empty()) return;
    for (const wchar_t* yes : {L"1", L"true", L"yes", L"on", L"ja", L"an"})
        if (_wcsicmp(s.c_str(), yes) == 0) return void(v = true);
    for (const wchar_t* no : {L"0", L"false", L"no", L"off", L"nein", L"aus"})
        if (_wcsicmp(s.c_str(), no) == 0) return void(v = false);
    odd(sec, key, s, "neither 1 nor 0, the usual value stays");
}

}  // namespace

void setModule(HMODULE m) { g_module = m; }
void setIniFile(const std::wstring& path) { g_otherIni = path; }

std::wstring iniGet(const wchar_t* sec, const wchar_t* key) { return readStr(sec, key); }


// The file is plain ASCII with CRLF or LF. The value's line keeps its key, its padding and its comment.
bool iniSet(const wchar_t* sec, const wchar_t* key, const wchar_t* value) {
    const std::wstring path = iniPath();
    std::string text;
    if (FILE* f = _wfopen(path.c_str(), L"rb")) {
        char buf[8192];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
        fclose(f);
    }
    auto narrow = [](const wchar_t* w) {
        std::string s;
        for (; *w; ++w) s.push_back(*w < 128 ? static_cast<char>(*w) : '?');
        return s;
    };
    auto lower = [](std::string s) {
        for (char& c : s)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return s;
    };
    const std::string nl = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    const std::string s = lower(narrow(sec)), k = lower(narrow(key)), v = narrow(value);
    size_t pos = 0, secEnd = std::string::npos;  // secEnd: where a new key of this section goes
    bool in = false, done = false;
    while (pos < text.size() && !done) {
        size_t e = text.find('\n', pos);
        const size_t next = e == std::string::npos ? text.size() : e + 1;
        size_t le = e == std::string::npos ? text.size() : e;
        if (le > pos && text[le - 1] == '\r') le--;
        size_t a = pos;
        while (a < le && (text[a] == ' ' || text[a] == '\t')) a++;
        if (a < le && text[a] == '[') {
            if (in) break;  // the next section: the key is not in ours
            const size_t c = text.find(']', a);
            in = c != std::string::npos && c < le && lower(text.substr(a + 1, c - a - 1)) == s;
            if (in) secEnd = next;
        } else if (in && a < le && text[a] != ';') {
            size_t q = a;
            while (q < le && text[q] != '=' && text[q] != ' ' && text[q] != '\t') q++;
            size_t eq = q;
            while (eq < le && (text[eq] == ' ' || text[eq] == '\t')) eq++;
            if (eq < le && text[eq] == '=' && lower(text.substr(a, q - a)) == k) {
                size_t vs = eq + 1;
                while (vs < le && (text[vs] == ' ' || text[vs] == '\t')) vs++;
                size_t semi = text.find(';', vs);
                if (semi == std::string::npos || semi > le) semi = le;
                size_t ve = semi;
                while (ve > vs && (text[ve - 1] == ' ' || text[ve - 1] == '\t')) ve--;
                std::string put = v;
                if (semi < le) {  // the comment stays in its column when the new value leaves room
                    const size_t width = semi - vs;
                    put.append(put.size() + 1 < width ? width - put.size() : 1, ' ');
                    text.replace(vs, semi - vs, put);
                } else {
                    text.replace(vs, ve - vs, put);
                }
                done = true;
            }
            if (!done) secEnd = next;
        } else if (in && a < le) {
            // a comment line inside the section: new keys still go after the last key line
        }
        pos = next;
    }
    if (!done) {
        const std::string line = narrow(key) + " = " + v + nl;
        if (secEnd != std::string::npos) text.insert(secEnd, line);
        else {
            if (!text.empty() && text.back() != '\n') text += nl;
            text += nl + "[" + narrow(sec) + "]" + nl + line;
        }
    }
    const std::wstring tmp = path + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());  // Windows keeps the file cached: drop that
    return true;
}

const std::wstring& dir() {
    if (g_dir.empty()) {
        wchar_t p[MAX_PATH];
        GetModuleFileNameW(g_module, p, MAX_PATH);
        g_dir = p;
        g_dir = g_dir.substr(0, g_dir.find_last_of(L"\\/") + 1);
    }
    return g_dir;
}

double now() {
    static LARGE_INTEGER f = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return x;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(f.QuadPart);
}

uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        h += static_cast<uint8_t>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

bool gameInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
namespace {
int g_testVk[8] = {}, g_testVks = 0;
double g_testVkUntil = 0;
}  // namespace
void testKeys(const int* vks, int n, double seconds) {
    g_testVks = 0;
    for (int i = 0; i < n && i < 8; i++) g_testVk[g_testVks++] = vks[i];
    g_testVkUntil = now() + seconds;
}
bool testHeld(int vk) {
    if (!cfg.test || !g_testVks || now() > g_testVkUntil) return false;
    for (int i = 0; i < g_testVks; i++) {
        const int k = g_testVk[i];
        if (k == vk || (k == VK_SHIFT && (vk == VK_LSHIFT || vk == VK_RSHIFT)) || (k == VK_MENU && (vk == VK_LMENU || vk == VK_RMENU)) || (k == VK_CONTROL && (vk == VK_LCONTROL || vk == VK_RCONTROL)))
            return true;
    }
    return false;
}
bool keyHeld(int vk) {
    if (vk <= 0) return false;
    if (testHeld(vk)) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) return false;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

namespace {
int g_units, g_degVotes, g_radVotes;
void dirFrom(const Vector3& rot, bool degrees, float& x, float& y, float& z) {
    const float k = degrees ? kDeg : 1.f;
    const float px = rot.x * k, yz = rot.z * k;
    x = -std::sin(yz) * std::cos(px);
    y = std::cos(yz) * std::cos(px);
    z = std::sin(px);
}
}  // namespace

int camUnits() { return g_units; }

void learnCamUnits() {
    if (g_units != 0 || !CAM::IS_GAMEPLAY_CAM_RENDERING()) return;
    const Ped p = me();
    if (!p.valid()) return;
    const Vector3 c = CAM::GET_GAMEPLAY_CAM_COORD();
    const Vector3 rot = CAM::GET_GAMEPLAY_CAM_ROT(2);
    Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
    at.z += 0.4f;
    float tx = at.x - c.x, ty = at.y - c.y, tz = at.z - c.z;
    const float l = std::sqrt(tx * tx + ty * ty + tz * tz);
    if (l < 0.3f) return;
    tx /= l, ty /= l, tz /= l;
    float x, y, z;
    dirFrom(rot, true, x, y, z);
    const float dd = x * tx + y * ty + z * tz;
    dirFrom(rot, false, x, y, z);
    const float dr = x * tx + y * ty + z * tz;
    if (std::fabs(dd - dr) < 0.4f) return;  // this angle can't tell them apart
    if (dd > 0.8f && dd > dr) ++g_degVotes;
    if (dr > 0.8f && dr > dd) ++g_radVotes;
    if (g_degVotes >= 12 && g_degVotes > g_radVotes * 4) g_units = 1;
    if (g_radVotes >= 12 && g_radVotes > g_degVotes * 4) g_units = 2;
    if (g_units) log("camera rotations are %s", g_units == 1 ? "degrees" : "radians");
}

static float g_camTurn = 0;
float camTurn() { return g_camTurn; }
void setCamTurn(float d) { g_camTurn = wrap180(d); }
float camYaw() {
    const float z = CAM::GET_GAMEPLAY_CAM_ROT(2).z;
    return wrap180((g_units == 1 ? z : z / kDeg) + g_camTurn);
}

// a model's own number: 16 hexadecimal digits, as the game and VicePeds write it. Anything else: the usual one stays.
void readHash(const wchar_t* sec, const wchar_t* key, uint64_t& v) {
    std::wstring s = readStr(sec, key);
    if (s.empty()) return;
    if (s.size() > 2 && s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) s = s.substr(2);
    wchar_t* end = nullptr;
    const uint64_t n = s.size() <= 16 && s.size() >= 12 ? wcstoull(s.c_str(), &end, 16) : 0;
    if (n && end && !*end) v = n;
    else log("config: [%ls] %ls = %.40ls: not a model's number, the usual one stays", sec, key, s.c_str());
}

// VicePeds writes down which characters it has put into the game: number, height, name, file, ... with tabs between them.
// Is the Flash of the settings not among them, but one called "Flash" is: that one.
void flashFromList(uint64_t& model) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (dir() + L"Custom Characters\\loader\\list.txt").c_str(), L"rb") || !f) return;
    char line[1024];
    uint64_t named = 0;
    bool there = false;
    while (fgets(line, sizeof line, f)) {
        char* end = nullptr;
        const uint64_t n = strtoull(line, &end, 16);
        if (!n || !end || *end != '\t') continue;
        there = there || n == model;
        const char* name = strchr(end + 1, '\t');
        if (name && !named && !_strnicmp(name + 1, "Flash\t", 6)) named = n;
    }
    fclose(f);
    if (there || !named) return;
    log("config: the Flash of VicePeds' list is %016llx here, that one is taken", static_cast<unsigned long long>(named));
    model = named;
}

void loadConfig() {
    Config c;  // defaults, then the file
    readI(L"transform", L"combo_presses", c.comboPresses);
    readF(L"transform", L"combo_window", c.comboWindow);
    readB(L"transform", L"require_sprint", c.requireSprint);
    readB(L"transform", L"swap_character", c.swapCharacter);
    readB(L"transform", L"fallback_own", c.fallbackOwn);
    readHash(L"transform", L"flash_model", c.flashModel);
    flashFromList(c.flashModel);
    readB(L"transform", L"flash_effect", c.flashEffect);
    readB(L"camera", L"only_smooth", c.camOnlySmooth);
    readB(L"debug", L"self_test", c.selfTest);
    readB(L"camera", L"smooth_height", c.camSmoothHeight);
    readF(L"camera", L"height_time", c.camHeightTime);
    c.camHeightTime = clampf(c.camHeightTime, 0.03f, 1.f);
    readB(L"effects", L"enabled", c.fxOn);
    readB(L"effects", L"overlay", c.fxOverlay);
    readB(L"effects", L"bolts", c.fxBolts);
    readB(L"effects", L"trails", c.fxTrails);
    readB(L"effects", L"vignette", c.fxVignette);
    readB(L"effects", L"lights", c.fxLights);
    readB(L"effects", L"sparks", c.fxSparks);
    readB(L"effects", L"body_particles", c.fxBodyParticles);
    readB(L"effects", L"shake", c.fxShake);
    readB(L"effects", L"level_pulse", c.fxLevelPulse);
    readI(L"effects", L"quality", c.fxQuality);
    readF(L"effects", L"bolt_amount", c.fxBoltAmount);
    readF(L"effects", L"blue_share", c.fxBlue);
    readF(L"effects", L"blood", c.fxBlood);
    c.fxBlood = clampf(c.fxBlood, 0.f, 2.f);
    {   // a colour by its name (or its number)
        static const wchar_t* const names[] = {L"orange", L"red", L"yellow", L"blue", L"purple", L"green", L"white", L"black", L"custom"};
        const auto named = [&](const wchar_t* key, int& to) {
            const std::wstring s = readStr(L"effects", key);
            for (int i = 0; i < 9; i++)
                if (_wcsicmp(s.c_str(), names[i]) == 0 || (s.size() == 1 && s[0] == L'0' + i)) to = i;
        };
        named(L"color", c.fxColor), named(L"trail_color", c.fxTrailColor);  // ("same", or nothing: the lightning's)
        parseHex(readStr(L"effects", L"custom_color"), c.fxRgb), parseHex(readStr(L"effects", L"trail_custom_color"), c.fxTrailRgb);
    }
    readF(L"effects", L"trail_length", c.fxTrailLength);
    readF(L"effects", L"trail_width", c.fxTrailWidth);
    readF(L"effects", L"trail_brightness", c.fxTrailBright);
    readB(L"effects", L"trail_glow", c.fxTrailGlow);
    c.fxTrailWidth = clampf(c.fxTrailWidth, 0.2f, 4.f);
    c.fxTrailBright = clampf(c.fxTrailBright, 0.2f, 2.f);
    readF(L"effects", L"vignette_strength", c.fxVignetteStrength);
    readF(L"effects", L"light_strength", c.fxLightStrength);
    c.fxQuality = c.fxQuality < 1 ? 1 : c.fxQuality > 3 ? 3 : c.fxQuality;
    readB(L"effects", L"bolt_depth", c.fxBoltDepth);
    readB(L"effects", L"bolt_body", c.fxBoltBody);
    readF(L"effects", L"bolt_width", c.fxBoltWidth);
    readF(L"effects", L"bolt_bright", c.fxBoltBright);
    readF(L"effects", L"bolt_glow", c.fxBoltGlow);
    c.fxBoltWidth = clampf(c.fxBoltWidth, 0.3f, 3.f), c.fxBoltBright = clampf(c.fxBoltBright, 0.2f, 2.f), c.fxBoltGlow = clampf(c.fxBoltGlow, 0.f, 3.f);
    c.fxBlue = clampf(c.fxBlue, 0.f, 0.3f);
    c.fxBoltAmount = clampf(c.fxBoltAmount, 0.f, 3.f);
    c.fxTrailLength = clampf(c.fxTrailLength, 0.f, 3.f);
    c.fxVignetteStrength = clampf(c.fxVignetteStrength, 0.f, 2.f);
    c.fxLightStrength = clampf(c.fxLightStrength, 0.f, 4.f);
    readB(L"hud", L"enabled", c.hudOn);
    readB(L"hud", L"banners", c.hudBanners);
    readF(L"hud", L"x", c.hudX);
    readF(L"hud", L"y", c.hudY);
    readF(L"hud", L"scale", c.hudScale);
    readF(L"hud", L"banner_y", c.hudBannerY);
    c.hudScale = clampf(c.hudScale, 0.5f, 2.5f);
    readB(L"sound", L"enabled", c.sndOn);
    readF(L"sound", L"master", c.sndMaster);
    readF(L"sound", L"crackle", c.sndCrackle);
    readF(L"sound", L"wind", c.sndWind);
    readF(L"sound", L"bang", c.sndBang);
    readF(L"sound", L"level", c.sndLevel);
    readF(L"sound", L"zap", c.sndZap);
    c.sndMaster = clampf(c.sndMaster, 0.f, 2.f);
    readB(L"transform", L"seamless", c.seamless);
    readB(L"transform", L"prepare_ahead", c.prepareAhead);
    readF(L"transform", L"charge_time", c.chargeTime);
    readB(L"transform", L"own_follows", c.ownFollows);
    readB(L"player", L"god_mode", c.godMode);
    readB(L"police", L"war", c.police);
    readB(L"police", L"reinforcements", c.policeBackup);
    readB(L"police", L"crimes", c.policeCrimes);
    readB(L"police", L"normal_too", c.policeNormal);
    readI(L"police", L"max_stars", c.policeMax);
    c.policeMax = std::max(1, std::min(6, c.policeMax));
    readB(L"police", L"red_edge", c.policeRedEdge);
    readB(L"police", L"jerk", c.policeJerk);
    readI(L"police", L"hits", c.policeHits);
    c.policeHits = std::max(0, std::min(2, c.policeHits));

    readF(L"police", L"strength", c.policeStrength);
    c.policeStrength = std::max(0.25f, std::min(2.f, c.policeStrength));
    readB(L"transform", L"keep_wanted", c.keepWanted);
    readB(L"transform", L"keep_weapons", c.keepWeapons);
    readF(L"transform", L"own_below", c.ownBelow);
    c.ownBelow = clampf(c.ownBelow, 0.f, 40.f);
    c.chargeTime = clampf(c.chargeTime, 0.f, 3.f);
    readF(L"transform", L"status_x", c.statusX);
    readF(L"transform", L"status_y", c.statusY);
    readB(L"levels", L"enabled", c.levels);
    readF(L"levels", L"single_press_delay", c.singlePressDelay);
    readF(L"levels", L"level1_kmh", c.levelKmh[0]);
    readF(L"levels", L"level2_kmh", c.levelKmh[1]);
    readF(L"levels", L"level3_kmh", c.levelKmh[2]);
    readF(L"levels", L"level1_fx", c.levelFx[0]);
    readF(L"levels", L"level2_fx", c.levelFx[1]);
    readF(L"levels", L"level3_fx", c.levelFx[2]);
    readF(L"levels", L"ease", c.levelEase);
    readI(L"levels", L"start_level", c.startLevel);
    readB(L"everyday", L"enabled", c.everyOn);
    readF(L"everyday", L"kmh", c.everyKmh);
    readF(L"everyday", L"accel_time", c.everyAccel);
    readF(L"everyday", L"road_help", c.everyRoad);
    readF(L"everyday", L"fx", c.everyFx);
    readB(L"boost", L"enabled", c.boostOn);
    c.everyKmh = clampf(c.everyKmh, 30.f, 300.f), c.everyAccel = clampf(c.everyAccel, 0.5f, 12.f), c.everyRoad = clampf(c.everyRoad, 0.f, 1.f), c.everyFx = clampf(c.everyFx, 0.f, 1.f);
    for (float& v : c.levelKmh) v = clampf(v, 10.f, 700.f);
    for (float& v : c.levelFx) v = clampf(v, 0.f, 1.f);
    c.singlePressDelay = clampf(c.singlePressDelay, 0.1f, 1.5f);
    c.levelEase = clampf(c.levelEase, 0.05f, 10.f);
    c.startLevel = c.startLevel < 0 ? 0 : c.startLevel > 3 ? 3 : c.startLevel;
    readF(L"speed", L"max_speed_kmh", c.maxSpeedKmh);
    readF(L"speed", L"accel_time", c.accelTime);
    readF(L"speed", L"release_stop_time", c.releaseStopTime);
    readF(L"speed", L"brake_stop_time", c.brakeStopTime);
    readB(L"speed", L"gun_frees", c.gunFrees);
    readF(L"steering", L"steer_rate", c.steerRate);
    readF(L"steering", L"steer_ramp", c.steerRamp);
    readF(L"steering", L"steer_at_max", c.steerAtMax);
    readF(L"steering", L"grip_rate", c.gripRate);
    readF(L"steering", L"grip_at_max", c.gripAtMax);
    readF(L"steering", L"stick_deadzone", c.stickDeadzone);
    readF(L"steering", L"steer_at_slow", c.steerAtSlow);
    readF(L"steering", L"stick_smooth", c.stickSmooth);
    readB(L"steering", L"stick_centre", c.stickCentre);
    readB(L"steering", L"straighten", c.straighten);
    readF(L"steering", L"road_help", c.roadHelp);
    c.steerAtSlow = clampf(c.steerAtSlow, 0.2f, 4.f);
    c.stickSmooth = clampf(c.stickSmooth, 0.f, 0.5f);
    c.stickDeadzone = clampf(c.stickDeadzone, 0.f, 0.6f);
    c.roadHelp = clampf(c.roadHelp, 0.f, 1.f);
    readB(L"steering", L"mouse_steers", c.mouseSteers);
    readF(L"physics", L"force_per_unit", c.forcePerUnit);
    readF(L"physics", L"max_force", c.maxForce);
    readF(L"physics", L"integral_gain", c.integralGain);
    readF(L"physics", L"anim_rate_max", c.animRateMax);
    readF(L"physics", L"leg_boost", c.legBoost);
    { int r = c.research ? 1 : 0; readI(L"research", L"enabled", r); c.research = r != 0; }
    readF(L"research", L"leg_try", c.legTry);
    readF(L"research", L"write", c.researchWrite);
    readF(L"research", L"sprint", c.researchSprint);
    { int r = c.camEnabled ? 1 : 0; readI(L"camera", L"enabled", r); c.camEnabled = r != 0; }
    readF(L"camera", L"start_kmh", c.camStartKmh);
    readF(L"camera", L"full_kmh", c.camFullKmh);
    readF(L"camera", L"fov_extra", c.camFovExtra);
    readF(L"camera", L"pull_back", c.camPullBack);
    readF(L"camera", L"height", c.camHeight);
    readF(L"camera", L"blur", c.camBlur);
    readF(L"camera", L"ease", c.camEase);
    c.camFovExtra = clampf(c.camFovExtra, 0.f, 60.f);
    c.camPullBack = clampf(c.camPullBack, 0.f, 12.f);
    readF(L"camera", L"distance_full_kmh", c.camDistFullKmh);
    readF(L"camera", L"hold", c.camHold);
    readB(L"camera", L"pitch_limit", c.camPitchLimit);
    readF(L"camera", L"pitch_min", c.camPitchMin);
    readF(L"camera", L"pitch_max", c.camPitchMax);
    c.camPitchMin = clampf(c.camPitchMin, -80.f, 0.f);
    c.camPitchMax = clampf(c.camPitchMax, c.camPitchMin + 5.f, 80.f);
    c.camHold = clampf(c.camHold, 0.f, 10.f);
    readB(L"speed", L"infinite_sprint", c.infiniteSprint);
    readB(L"speed", L"room_guard", c.roomGuard);
    readF(L"speed", L"room_world", c.roomWorld);
    readF(L"speed", L"room_world_scale", c.roomWorldScale);
    readF(L"speed", L"room_from", c.roomFrom);
    readF(L"speed", L"room_to", c.roomTo);
    readF(L"effects", L"light_base", c.fxLightBase);
    c.fxLightBase = clampf(c.fxLightBase, 0.f, 1.f);
    readB(L"effects", L"screen_tint", c.fxTint);
    readF(L"effects", L"screen_tint_strength", c.fxTintStrength);
    c.fxTintStrength = clampf(c.fxTintStrength, 0.f, 4.f);
    readB(L"speedster", L"enabled", c.spdOn);
    readF(L"speedster", L"run_world_speed", c.spdRunScale);
    readF(L"speedster", L"stand_world_speed", c.spdStandScale);
    c.spdRunScale = clampf(c.spdRunScale, 0.1f, 1.f);
    c.spdStandScale = clampf(c.spdStandScale, 0.02f, 1.f);
    readF(L"speedster", L"tap_window", c.spdTapWindow);
    c.spdTapWindow = clampf(c.spdTapWindow, 0.15f, 2.f);
    readB(L"speedster", L"read_playstation_pad", c.spdHid);
    readF(L"speedster", L"walk_kmh", c.spdWalkKmh);
    readF(L"speedster", L"jog_kmh", c.spdJogKmh);
    readF(L"speedster", L"sprint_kmh", c.spdSprintKmh);
    readF(L"speedster", L"ease", c.spdEase);
    c.spdEase = clampf(c.spdEase, 0.02f, 3.f);
    readB(L"speedster", L"felt_speed", c.spdFeltSpeed);
    readB(L"timewarp", L"enabled", c.warpOn);
    readB(L"timewarp", L"leg_rate", c.legRate);
    readF(L"timewarp", L"leg_rate_max", c.legRateMax);
    readF(L"timewarp", L"leg_rate_from_kmh", c.legRateFromKmh);
    c.legRateMax = clampf(c.legRateMax, 1.f, 4.f);
    c.legRateFromKmh = clampf(c.legRateFromKmh, 0.f, 400.f);
    readB(L"speedster", L"own_time", c.spdOwnTime);
    readB(L"speedster", L"own_clock", c.spdClock);
    readB(L"speedster", L"scene_exit_normal", c.spdSceneOut);
    readB(L"speedster", L"level_speed", c.spdLevelSpeed);
    readB(L"speedster", L"stand_free", c.spdFree);
    readB(L"speedster", L"air_fix", c.spdAirFix);
    readB(L"speedster", L"force_gait", c.spdGait);
    readHash(L"speedster", L"carrier_model", c.spdCarrierModel);
    readF(L"speedster", L"stop_distance", c.spdStopDist);
    c.spdStopDist = clampf(c.spdStopDist, 0.2f, 3.f);
    readB(L"speedster", L"push_objects", c.spdPush);
    readF(L"speedster", L"push_kmh", c.spdPushKmh);
    c.spdPushKmh = clampf(c.spdPushKmh, 0.5f, 10.f);
    readB(L"speedster", L"instant_shots", c.spdShots);
    readB(L"speedster", L"ghost_carrier", c.spdGhost);
    readB(L"speedster", L"see_glass", c.spdGlass);
    readB(L"speedster", L"phase_through", c.spdPhase);
    readF(L"speedster", L"phase_after", c.spdPhaseAfter);
    readB(L"speedster", L"ghost_velocity", c.spdGhostVel);
    readB(L"speedster", L"doors", c.spdDoors);
    readB(L"speedster", L"semi_auto", c.spdSemi);
    readF(L"speedster", L"semi_interval", c.spdSemiGap);
    readB(L"speedster", L"real_ammo", c.spdAmmo);
    readF(L"speedster", L"reload_time", c.spdReload);
    c.spdReload = clampf(c.spdReload, 0.3f, 10.f);
    readB(L"speedster", L"keep_gun", c.spdKeepGun);
    readF(L"speedster", L"shot_interval", c.spdShotGap);
    readI(L"speedster", L"shot_damage", c.spdShotDamage);
    readI(L"speedster", L"bullets", c.spdBullets);
    readB(L"steering", L"hid_sticks", c.hidSticks);
    readF(L"speedster", L"air_gravity", c.spdAirGravity);
    c.spdAirGravity = clampf(c.spdAirGravity, 0.2f, 3.f);
    readB(L"speedster", L"world_look", c.spdLook);
    readF(L"speedster", L"world_look_strength", c.spdLookStrength);
    c.spdLookStrength = clampf(c.spdLookStrength, 0.f, 3.f);
    readB(L"speedster", L"afterimages", c.spdAfter);
    readF(L"speedster", L"afterimages_strength", c.spdAfterStrength);
    c.spdAfterStrength = clampf(c.spdAfterStrength, 0.f, 4.f);
    readB(L"fist", L"enabled", c.fistOn);
    readB(L"fist", L"auto_target", c.fistTarget);
    readB(L"fist", L"vehicles", c.fistCars);
    readB(L"fist", L"marker", c.fistMarker);
    readF(L"fist", L"radius", c.fistRadius);
    readB(L"gait", L"enabled", c.gaitOn);
    readF(L"gait", L"from_kmh", c.gaitFrom);
    readF(L"gait", L"pace", c.gaitPace);
    readF(L"gait", L"lean", c.gaitLean);
    c.gaitFrom = clampf(c.gaitFrom, 5.f, 200.f), c.gaitPace = clampf(c.gaitPace, 0.5f, 1.6f), c.gaitLean = clampf(c.gaitLean, 0.f, 2.f);
    readB(L"attack", L"enabled", c.atkOn);
    readB(L"attack", L"punch", c.atkPunch);
    readB(L"attack", L"vibe", c.atkVibe);
    readB(L"attack", L"combo", c.atkCombo);
    readB(L"attack", L"bolt", c.atkBolt);
    readB(L"attack", L"deadly", c.atkDeadly);
    readB(L"attack", L"shake", c.atkShake);
    readB(L"attack", L"effects", c.atkFx);
    readB(L"attack", L"air", c.atkAir);
    readF(L"attack", L"air_strength", c.atkAirStrength);
    readB(L"attack", L"dust", c.atkDust);
    readB(L"attack", L"ghosts", c.atkGhosts);
    readB(L"attack", L"pause", c.atkPause);
    readF(L"attack", L"bolts", c.atkBolts);
    readB(L"attack", L"knife", c.knifeOn);
    readF(L"attack", L"knife_range", c.knifeRange);
    readI(L"attack", L"knife_stabs", c.knifeStabs);
    c.knifeRange = clampf(c.knifeRange, 3.f, 40.f), c.knifeStabs = std::max(5, std::min(60, c.knifeStabs));
    c.atkBolts = clampf(c.atkBolts, 0.f, 3.f), c.atkAirStrength = clampf(c.atkAirStrength, 0.f, 2.f);
    readF(L"attack", L"strength", c.atkStrength);
    c.atkStrength = clampf(c.atkStrength, 0.2f, 3.f);
    readF(L"attack", L"volume", c.sndAttack);
    readB(L"phase", L"enabled", c.phaseOn);
    readB(L"phase", L"always", c.phaseAlways);
    readB(L"phase", L"people", c.phasePeople);
    readB(L"phase", L"shred", c.phaseShred);
    readB(L"phase", L"cars", c.phaseCars);
    readB(L"phase", L"gates", c.phaseGates);
    readB(L"phase", L"effect", c.phaseFx);
    readF(L"phase", L"effect_strength", c.phaseStrength);
    c.phaseStrength = clampf(c.phaseStrength, 0.f, 2.f);
    readF(L"phase", L"effect_shift", c.phaseShift);
    c.phaseShift = clampf(c.phaseShift, 0.2f, 3.f);
    readF(L"sound", L"phase", c.sndPhase);
    readB(L"speedster", L"trail", c.spdTrail);
    readF(L"speedster", L"trail_strength", c.spdTrailStrength);
    c.spdTrailStrength = clampf(c.spdTrailStrength, 0.f, 3.f);
    readB(L"speedster", L"heartbeat", c.spdHeart);
    readB(L"speedster", L"watchdog", c.spdWatchdog);
    readF(L"sound", L"whoom", c.sndWhoom);
    readF(L"sound", L"heartbeat", c.sndHeart);
    readF(L"steering", L"turn_ease", c.turnEase);
    readF(L"steering", L"pad_steer_dead", c.padSteerDead);
    readF(L"steering", L"pad_steer_curve", c.padSteerCurve);
    c.padSteerDead = clampf(c.padSteerDead, 0.f, 80.f);
    readHash(L"physics", L"carrier_model", c.carrierModel);
    readB(L"physics", L"set_heading", c.setHeading);
    readB(L"physics", L"ground_snap", c.groundSnap);
    readF(L"physics", L"snap_max_height", c.snapMaxHeight);
    readF(L"physics", L"snap_down_speed", c.snapDownSpeed);
    readB(L"physics", L"no_ragdoll", c.noRagdoll);
    readB(L"physics", L"no_fall_damage", c.noFallDamage);
    readB(L"ground", L"enabled", c.groundFollow);
    readB(L"menu", L"enabled", c.menuOn);
    readF(L"menu", L"pad_hold", c.menuPadHold);
    readF(L"menu", L"scale", c.menuScale);
    readB(L"menu", L"mouse", c.menuMouse);
    readF(L"menu", L"mouse_speed", c.menuMouseSpeed);
    c.menuPadHold = clampf(c.menuPadHold, 0.2f, 3.f);
    c.menuScale = clampf(c.menuScale, 0.5f, 2.f);
    c.menuMouseSpeed = clampf(c.menuMouseSpeed, 0.1f, 5.f);
    readB(L"slide", L"enabled", c.slideOn), readB(L"slide", L"sparks", c.slideSparks);
    readF(L"slide", L"min_kmh", c.slideMinKmh), readF(L"slide", L"time", c.slideTime);
    c.slideMinKmh = clampf(c.slideMinKmh, 20.f, 400.f), c.slideTime = clampf(c.slideTime, 0.4f, 6.f);
    readB(L"wall", L"enabled", c.wallOn);
    readB(L"wall", L"run_down", c.wallDown);
    readF(L"wall", L"min_kmh", c.wallMinKmh);
    readF(L"wall", L"pace", c.wallPace);
    readF(L"wall", L"boost", c.wallBoost);
    readF(L"wall", L"camera", c.wallCam);
    readB(L"wall", L"sparks", c.wallSparks);
    c.wallMinKmh = clampf(c.wallMinKmh, 20.f, 400.f);
    c.wallPace = clampf(c.wallPace, 0.15f, 1.5f);
    c.wallBoost = clampf(c.wallBoost, 1.f, 3.f);
    c.wallCam = clampf(c.wallCam, 0.f, 1.5f);
    readB(L"water", L"enabled", c.waterOn);
    readF(L"water", L"min_kmh", c.waterMinKmh);
    readF(L"water", L"sink_time", c.waterSinkTime);
    readB(L"water", L"spray", c.waterSpray);
    readF(L"water", L"spray_amount", c.waterSprayAmount);
    readF(L"water", L"ride_height", c.waterLift);
    readF(L"water", L"calm", c.waterCalm);
    c.waterCalm = clampf(c.waterCalm, 0.f, 1.f);
    c.waterLift = clampf(c.waterLift, 0.f, 1.5f);
    c.waterMinKmh = clampf(c.waterMinKmh, 20.f, 400.f);
    c.waterSinkTime = clampf(c.waterSinkTime, 0.1f, 5.f);
    c.waterSprayAmount = clampf(c.waterSprayAmount, 0.f, 4.f);
    readB(L"nav", L"enabled", c.navOn);
    readB(L"nav", L"road_route", c.navRoad);
    readB(L"nav", L"minimap_zoom", c.navZoom);
    readF(L"nav", L"minimap_zoom_strength", c.navZoomK);
    c.navZoomK = clampf(c.navZoomK, 0.3f, 1.5f);
    readB(L"nav", L"distance", c.navDistance);
    readF(L"nav", L"arrive_radius", c.navRadius);
    readB(L"nav", L"clear_on_arrival", c.navClear);
    c.navRadius = clampf(c.navRadius, 3.f, 200.f);
    readF(L"sound", L"water", c.sndWater);
    readF(L"sound", L"arrive", c.sndArrive);
    readB(L"smooth", L"ghost_carrier", c.smoothGhost);
    readF(L"smooth", L"snap_time", c.smoothSnap);
    readB(L"smooth", L"pass_thin_things", c.smoothThin);
    readF(L"smooth", L"side_room", c.smoothSide);
    readF(L"smooth", L"camera_turn_time", c.camTurnTime);
    readB(L"smooth", L"even_steps", c.smoothEven);
    readB(L"smooth", L"effects_sync", c.fxSync);
    c.smoothSnap = clampf(c.smoothSnap, 0.f, 0.5f);
    c.smoothSide = clampf(c.smoothSide, 0.f, 1.5f);
    c.camTurnTime = clampf(c.camTurnTime, 0.f, 0.5f);
    readF(L"ground", L"drop_height", c.dropHeight);
    readF(L"ground", L"gain", c.groundGain);
    c.dropHeight = clampf(c.dropHeight, 0.3f, 20.f);
    c.groundGain = clampf(c.groundGain, 1.f, 40.f);
    readB(L"jump", L"enabled", c.jump);
    readF(L"jump", L"speed", c.jumpSpeed);
    readF(L"jump", L"air_steer", c.airSteer);
    c.jumpSpeed = clampf(c.jumpSpeed, 1.f, 25.f);
    readB(L"animation", L"force_sprint", c.forceSprint);
    readI(L"animation", L"sprint_mode", c.sprintMode);
    readB(L"animation", L"lean", c.lean);
    readF(L"animation", L"lean_max", c.leanMax);
    readF(L"animation", L"lean_min", c.leanMin);
    readF(L"animation", L"lean_full_kmh", c.leanFullKmh);
    readF(L"animation", L"lean_curve", c.leanCurve);
    readF(L"animation", L"lean_brake", c.leanBrake);
    readF(L"animation", L"lean_ease", c.leanEase);
    readF(L"animation", L"lean_sign", c.leanSign);
    readF(L"animation", L"roll_sign", c.rollSign);
    c.leanMax = clampf(c.leanMax, 0.f, 45.f);
    c.leanMin = clampf(c.leanMin, 0.f, c.leanMax);
    c.leanCurve = clampf(c.leanCurve, 0.f, 35.f);
    c.leanBrake = clampf(c.leanBrake, 0.f, 30.f);
    readB(L"obstacles", L"enabled", c.obstacles);
    readF(L"obstacles", L"lookahead", c.lookahead);
    readF(L"obstacles", L"slide_angle", c.slideAngle);
    readF(L"obstacles", L"stop_distance", c.stopDistance);
    readF(L"obstacles", L"side_offset", c.sideOffset);
    readI(L"obstacles", L"probe_flags", c.probeFlags);
    readB(L"obstacles", L"solid", c.solidOn);
    readB(L"obstacles", L"doors_solid", c.doorsSolid);
    readB(L"obstacles", L"knock", c.knockOn);
    readB(L"obstacles", L"knock_vehicles", c.knockCars);
    readB(L"obstacles", L"knock_people", c.knockPeople);
    readF(L"obstacles", L"knock_strength", c.knockStrength);
    readB(L"obstacles", L"unstick", c.unstick);
    readB(L"obstacles", L"hop_hedges", c.hopHedges);
    readF(L"ground", L"fall_gravity", c.fallGravity);
    readB(L"ground", L"preload", c.preload);
    readB(L"ground", L"back_if_under_map", c.underGuard);
    c.knockStrength = clampf(c.knockStrength, 0.f, 3.f);
    c.fallGravity = clampf(c.fallGravity, 5.f, 80.f);
    readF(L"keys", L"pad_brake_trigger", c.padBrakeTrigger);
    readF(L"log", L"sample_interval", c.sampleInterval);
    readB(L"log", L"samples", c.logSamples);
    readB(L"log", L"debug_overlay", c.debugOverlay);
    readB(L"test", L"enabled", c.test);
    bool asFinal = false;
    readB(L"test", L"as_final", asFinal);
    c.lab = c.test && !asFinal;
    // sane bounds, so a typo can't fling the player
    c.comboPresses = c.comboPresses < 2 ? 2 : c.comboPresses > 10 ? 10 : c.comboPresses;
    c.comboWindow = clampf(c.comboWindow, 0.3f, 5.f);
    c.maxSpeedKmh = clampf(c.maxSpeedKmh, 10.f, 600.f);
    c.accelTime = clampf(c.accelTime, 0.2f, 20.f);
    c.releaseStopTime = clampf(c.releaseStopTime, 0.1f, 10.f);
    c.brakeStopTime = clampf(c.brakeStopTime, 0.1f, 10.f);
    c.steerRamp = clampf(c.steerRamp, 0.01f, 2.f);
    c.forcePerUnit = clampf(c.forcePerUnit, 0.05f, 10.f);
    c.maxForce = clampf(c.maxForce, 0.f, 500.f);
    c.animRateMax = clampf(c.animRateMax, 0.5f, 1.15f);
    c.lookahead = clampf(c.lookahead, 0.05f, 2.f);
    c.sampleInterval = clampf(c.sampleInterval, 0.02f, 5.f);
    cfg = c;
    bind::load();
    {
        std::wstring l = readStr(L"general", L"language");
        for (const wchar_t ch : l)
            if (!iswalnum(ch) && ch != L'-' && ch != L'_') l.clear();  // (it becomes a file's name)
        lang::load(l.empty() || l.size() > 16 ? L"en" : l.c_str());
    }
    const bool file = GetFileAttributesW(iniPath().c_str()) != INVALID_FILE_ATTRIBUTES;
    log("config: %s; max %.0f km/h, 0-max %.1f s, release stop %.2f s, brake %.2f s, steer %.0f deg/s (ramp %.2f s, x%.2f "
        "at max), grip %.0f deg/s (x%.2f), force %.2f m/s per unit (max %.0f), combo %dx in %.1f s",
        file ? "SpeedForce.ini read" : "no SpeedForce.ini, defaults", c.maxSpeedKmh, c.accelTime, c.releaseStopTime,
        c.brakeStopTime, c.steerRate, c.steerRamp, c.steerAtMax, c.gripRate, c.gripAtMax, c.forcePerUnit, c.maxForce,
        c.comboPresses, c.comboWindow);
}

void log(const char* fmt, ...) {
    if (g_logDone) return;
    if (!g_log) {
        const std::wstring path = dir() + L"SpeedForce.log";
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) && a.nFileSizeLow > 8u * 1024 * 1024) {
            const std::wstring old = dir() + L"SpeedForce.old.log";
            DeleteFileW(old.c_str());
            MoveFileW(path.c_str(), old.c_str());
        }
        g_log = _wfsopen(path.c_str(), L"a", _SH_DENYWR);
        // (0.16.0) an earlier copy of the plugin may still hold it (its clean-up failed): then beside it, or all is lost
        if (!g_log) g_log = _wfsopen((dir() + L"SpeedForce\\SpeedForce.log").c_str(), L"a", _SH_DENYWR);
        if (!g_log) return;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);  // every line: the game can end without a goodbye, and the last lines are the ones that matter
    g_lastFlush = now();
}

void logFlush() {
    if (g_log) fflush(g_log);
}
void logClose() {
    g_logDone = true;
    if (g_log) fclose(g_log), g_log = nullptr;
}

void notify(const char* fmt, ...) {
    char buf[256] = "SpeedForce: ";
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + 12, sizeof(buf) - 12, fmt, ap);
    va_end(ap);
    showNotification(buf);
    log("notify: %s", buf + 12);
}
}  // namespace sf
