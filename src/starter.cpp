// SpeedForce - the unattended start of the game (tests only).
//
// Overnight tests start the game again after a crash, and its start screen waits for a button. VODKA can play a pad from
// a file (its own option LARP_INPUT_SCRIPT, read some seconds after the plugins are loaded). When the test script has just
// put down SpeedForce\autostart.txt (such a file; used once, no older than five minutes, and only with [test] enabled = 1)
// the option is set for this one run of the game. In any other start nothing here does anything.
#include <windows.h>

#include <string>

#include "common.h"
#include "pclock.h"

namespace sf::starter {
void begin() {  // from DllMain
    const std::wstring ask = dir() + L"SpeedForce\\autostart.txt", play = dir() + L"SpeedForce\\autostart_run.txt";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(ask.c_str(), GetFileExInfoStandard, &fa)) return;
    FILETIME nowT;
    GetSystemTimeAsFileTime(&nowT);
    const auto t64 = [](FILETIME f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    const bool fresh = t64(nowT) - t64(fa.ftLastWriteTime) < 300ull * 10000000ull;
    if (!fresh || !GetPrivateProfileIntW(L"test", L"enabled", 0, (dir() + L"SpeedForce.ini").c_str())) {
        DeleteFileW(ask.c_str());
        return;
    }
    DeleteFileW(play.c_str());
    if (!MoveFileW(ask.c_str(), play.c_str())) return;
    SetEnvironmentVariableW(L"LARP_INPUT_SCRIPT", play.c_str());
    log("starter: unattended start, VODKA plays the pad from autostart_run.txt");
}
}  // namespace sf::starter
