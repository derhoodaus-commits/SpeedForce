// SpeedForce - the language: see lang.h.
#include "lang.h"
#include <algorithm>
#include <map>
#include <mutex>
#include "common.h"

namespace sf::lang {
namespace {
std::mutex g_m;  // the overlay's thread asks as well
std::map<std::string, std::wstring> g_text;               // the chosen file
std::map<std::string, std::wstring> g_en;                 // what was asked for (for dump)
std::map<std::wstring, std::wstring*> g_keptW;            // texts handed out: they stay
std::map<std::string, std::string*> g_keptA;
std::vector<Lang> g_all;
bool g_comma = false;

std::string utf8(const std::wstring& s) {
    std::string o(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), o.data(), static_cast<int>(o.size()), nullptr, nullptr);
    return o;
}
std::wstring wide(const std::string& s) {
    std::wstring o(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), o.data(), static_cast<int>(o.size()));
    return o;
}
// the % places of a text, in their order: "%.0f", "%d", "%s" (a % with a space after it, "95 % of", is only a per cent sign)
std::wstring places(const std::wstring& s) {
    std::wstring o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != L'%') continue;
        size_t e = i + 1;
        while (e < s.size() && wcschr(L"0123456789.-+#lh", s[e])) e++;
        if (e < s.size()) o += s.substr(i, e - i + 1) + L";";
        i = e;
    }
    return o;
}
std::map<std::string, std::wstring> read(const std::wstring& path) {
    std::map<std::string, std::wstring> out;
    const HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    std::string s(std::min<DWORD>(GetFileSize(f, nullptr), 1u << 20), 0);
    DWORD n = 0;
    if (!ReadFile(f, s.data(), static_cast<DWORD>(s.size()), &n, nullptr)) n = 0;
    CloseHandle(f);
    s.resize(n);
    if (s.size() >= 3 && s.compare(0, 3, "\xEF\xBB\xBF") == 0) s.erase(0, 3);
    for (size_t p = 0; p < s.size();) {
        size_t e = s.find('\n', p);
        if (e == std::string::npos) e = s.size();
        std::string line = s.substr(p, e - p);
        p = e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        const size_t q = line.find('=');
        if (q == std::string::npos) continue;
        std::string k = line.substr(0, q), v = line.substr(q + 1);
        while (!k.empty() && k.back() == ' ') k.pop_back();
        while (!v.empty() && v.front() == ' ') v.erase(v.begin());
        if (!k.empty()) out[k] = wide(v);
    }
    return out;
}
std::wstring find(const char* key, const std::wstring& en) {
    if (cfg.test) g_en[key] = en;
    const auto it = g_text.find(key);
    return it == g_text.end() || (it->second.empty() && !en.empty()) || places(it->second) != places(en) ? en : it->second;
}
}  // namespace

void load(const wchar_t* name) {
    std::lock_guard<std::mutex> l(g_m);
    const std::wstring folder = dir() + L"SpeedForce\\lang\\";
    g_all = {{L"en", L"English"}};
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW((folder + L"*.txt").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            n.resize(n.size() - 4);
            if (_wcsicmp(n.c_str(), L"en") == 0 || n.size() > 16 || g_all.size() > 12) continue;
            auto t = read(folder + fd.cFileName);
            g_all.push_back({n, t.count("language.name") ? t["language.name"] : n});
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    g_text = read(folder + name + L".txt");
    g_comma = g_text.count("language.comma") && g_text["language.comma"] == L"1";
    static std::wstring said;
    const std::wstring now = std::wstring(name) + L" " + std::to_wstring(g_text.size());
    if (said != now) log("language: %ls, %zu texts from its file (%zu languages there)", name, g_text.size(), g_all.size()), said = now;
    if (g_text.empty() && _wcsicmp(name, L"en") != 0) log("language: SpeedForce\\lang\\%ls.txt is missing or empty: English", name);
}
const wchar_t* w(const char* key, const wchar_t* en) {
    std::lock_guard<std::mutex> l(g_m);
    const std::wstring s = find(key, en);
    std::wstring*& k = g_keptW[s];
    if (!k) k = new std::wstring(s);
    return k->c_str();
}
const char* a(const char* key, const char* en) {
    std::lock_guard<std::mutex> l(g_m);
    const std::string s = utf8(find(key, wide(en)));
    std::string*& k = g_keptA[s];
    if (!k) k = new std::string(s);
    return k->c_str();
}
bool comma() { return g_comma; }
const std::vector<Lang>& all() { return g_all; }
bool dump(const std::wstring& path) {
    std::lock_guard<std::mutex> l(g_m);
    const HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::string s;
    for (const auto& e : g_en) s += e.first + " = " + utf8(e.second) + "\r\n";
    DWORD n;
    WriteFile(f, s.data(), static_cast<DWORD>(s.size()), &n, nullptr);
    CloseHandle(f);
    return true;
}
}  // namespace sf::lang
