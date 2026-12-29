// SpeedForce for Larp More Better: lets VicePeds' Flash skin load there. Not needed, and without any effect, under VODKA.
//
// VicePeds adds a character by rebuilding two of the game's files (mods\rpf\common.rpf and a small texture store). Its file
// loader (vicerpf_mods.dll) sends the game to them when the game opens a file itself. Larp More Better 0.9 reads most of an
// archive with Microsoft's DirectStorage for PC (dstoragecore.dll), which opens the archive with Windows' CreateFileW, past
// the loader. The game then reads the original file at the rebuilt one's places and stops before its start screen
// (0x80000003 at larp.exe+0x1d72893).
//
// So the import "CreateFileW" of DirectStorage and of the launcher's own runtime leads here: when they open one of the game's
// archives for reading and mods\rpf holds a rebuilt one of that name, the rebuilt one is opened. Nothing else is changed, no
// file is written but the log. The launcher loads this file by itself, before the game starts to run; it does not need ViceHook.
// MIT License, see LICENSE.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <string>

namespace {
using CreateW = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
CreateW g_create = nullptr;  // Windows' own
std::wstring g_mods, g_rpf, g_game;  // the mods folder, mods\rpf (lower case), the game's folder (lower case); all without a \ at the end
std::atomic<int> g_logged{0};

void log(const wchar_t* text, const wchar_t* more = L"") {
    if (g_logged.fetch_add(1) > 200) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_mods + L"\\SpeedForce-LMB.log").c_str(), L"a, ccs=UTF-8") || !f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fwprintf(f, L"%02u:%02u:%02u.%03u %ls%ls\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, text, more);
    fclose(f);
}
// lower case, one kind of slash, no "\\?\", no "\.\"
std::wstring plain(const wchar_t* path) {
    std::wstring in(path), out;
    for (wchar_t& c : in) c = c == L'/' ? L'\\' : static_cast<wchar_t>(std::towlower(c));
    if (!in.compare(0, 4, L"\\\\?\\") || !in.compare(0, 4, L"\\??\\")) in.erase(0, 4);
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] == L'\\' && !out.empty() && out.back() == L'\\') continue;
        if (in[i] == L'.' && !out.empty() && out.back() == L'\\' && (i + 1 == in.size() || in[i + 1] == L'\\')) { i++; continue; }
        out += in[i];
    }
    return out;
}
bool ends(const std::wstring& s, const wchar_t* tail) {
    const size_t n = wcslen(tail);
    return s.size() >= n && !s.compare(s.size() - n, n, tail);
}
// the rebuilt file that stands for PATH, or nothing
std::wstring rebuilt(const wchar_t* path) {
    const std::wstring p = plain(path);
    if (!ends(p, L".rpf") && !ends(p, L".ttpf")) return {};
    std::wstring below;  // the path below the game's folder: the game calls that folder G:, the launcher opens it by its real name
    if (!p.compare(0, 3, L"g:\\")) below = p.substr(2);
    if (!g_game.empty() && p.size() > g_game.size() && !p.compare(0, g_game.size(), g_game) && p[g_game.size()] == L'\\') below = p.substr(g_game.size());
    if (below.empty()) return {};
    std::wstring mod = g_rpf + below;
    const DWORD a = GetFileAttributesW(mod.c_str());
    return a == INVALID_FILE_ATTRIBUTES || a & FILE_ATTRIBUTE_DIRECTORY ? std::wstring() : mod;
}
HANDLE WINAPI create(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE like) {
    if (path && disp == OPEN_EXISTING && !(access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE))) {
        const DWORD before = GetLastError();
        const std::wstring mod = rebuilt(path);
        if (!mod.empty()) {
            const HANDLE h = g_create(mod.c_str(), access, share | FILE_SHARE_READ, sa, disp, flags, like);
            log(h != INVALID_HANDLE_VALUE ? L"the rebuilt file is read for " : L"could not open the rebuilt file for ", path);
            if (h != INVALID_HANDLE_VALUE) return h;
        }
        SetLastError(before);
    }
    return g_create(path, access, share, sa, disp, flags, like);
}
// the place where MODULE keeps the address of the function NAME it imports
void** importOf(HMODULE module, const char* name) {
    const auto base = reinterpret_cast<uint8_t*>(module);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; d++) {
        if (!d->OriginalFirstThunk) continue;
        const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + d->OriginalFirstThunk);
        auto* at = reinterpret_cast<void**>(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, at++)
            if (!IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal) && !strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name, name)) return at;
    }
    return nullptr;
}
std::wstring folderOf(HMODULE m) {
    wchar_t p[1024];
    const DWORD n = GetModuleFileNameW(m, p, 1024);
    std::wstring s(p, n < 1024 ? n : 0);
    const size_t cut = s.find_last_of(L'\\');
    return cut == std::wstring::npos ? std::wstring() : s.substr(0, cut);
}
// where the game's own files are: the launcher says it in a variable, its setup wrote it beside larp.exe
std::wstring gameFolder(HMODULE runtime) {
    wchar_t v[1024];
    const DWORD n = GetEnvironmentVariableW(L"LARP_GAME_DIR", v, 1024);
    std::wstring s(v, n && n < 1024 ? n : 0);
    if (s.empty()) {
        const HANDLE f = CreateFileW((folderOf(runtime) + L"\\larp-game-dir.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            char b[2048];
            DWORD got = 0;
            ReadFile(f, b, sizeof b, &got, nullptr);
            CloseHandle(f);
            const char* from = got >= 3 && !memcmp(b, "\xEF\xBB\xBF", 3) ? b + 3 : b;
            const int w = MultiByteToWideChar(CP_UTF8, 0, from, static_cast<int>(b + got - from), v, 1023);
            s.assign(v, w > 0 ? w : 0);
        }
    }
    while (!s.empty() && (s.back() <= L' ' || s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s.empty() ? s : plain(s.c_str());
}
void begin(HMODULE self) {
    const HMODULE runtime = GetModuleHandleW(L"larp_runtime.dll");
    if (!runtime) return;  // VODKA or another launcher: nothing to do
    g_mods = folderOf(self);
    g_rpf = plain((g_mods + L"\\rpf").c_str());
    g_game = gameFolder(runtime);
    DeleteFileW((g_mods + L"\\SpeedForce-LMB.log").c_str());
    g_create = reinterpret_cast<CreateW>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "CreateFileW"));
    if (!g_create) return log(L"no CreateFileW: nothing changed");
    std::wstring where;
    for (const wchar_t* name : {L"dstoragecore.dll", L"dstorage.dll", L"larp_runtime.dll"}) {
        const HMODULE m = GetModuleHandleW(name);
        void** at = m ? importOf(m, "CreateFileW") : nullptr;
        DWORD old = 0;
        if (!at || !VirtualProtect(at, sizeof *at, PAGE_READWRITE, &old)) {
            where += std::wstring(L" NOT ") + name;
            continue;
        }
        InterlockedExchangePointer(at, reinterpret_cast<void*>(&create));
        VirtualProtect(at, sizeof *at, old, &old);
        where += std::wstring(L" ") + name;
    }
    log((L"ready in" + where + L"; the game's folder is ").c_str(), g_game.empty() ? L"not known" : g_game.c_str());
}
}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, LPVOID) {
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        // the launcher's code leads here from now on: this file stays until the game ends
        HMODULE stay = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&DllMain), &stay);
        begin(self);
    }
    return TRUE;
}
