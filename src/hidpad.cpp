// SpeedForce - the d-pad of a PlayStation pad, read straight from the pad (see hidpad.h).
//
// ViceHook's pad state does not carry the player's DualShock 4 (its presses reach us only as the game's own controls,
// 2026-12-20), and no game control is known to be the d-pad on foot. Kerosene reads the pad itself for its menu, over
// HID and read only; this does the same for one thing, the d-pad.
#include "hidpad.h"

#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <thread>
#include <vector>

#include "common.h"

namespace sf::hidpad {
namespace {
Worker g_thread;
std::atomic<bool> g_run{false}, g_connected{false};
std::atomic<int> g_presses[4];  // up, right, down, left: presses since they were last taken
std::atomic<int> g_reports{0}, g_hat{8};
std::atomic<unsigned> g_raw{0x00008080u};  // LX | LY << 8 | L2 << 16 | R2 << 24, as the pad sends them
std::atomic<unsigned> g_buttons{0}, g_right{0x8080u};  // the right stick: x | y << 8
std::atomic<unsigned long long> g_rawMs{0}, g_fed{0};
HANDLE g_stopEvent = nullptr;
char g_name[64] = "none";

struct Pad {
    HANDLE h = INVALID_HANDLE_VALUE;
    int pid = 0;
    int reportLen = 0;
};

const wchar_t* padName(int pid) {
    switch (pid) {
        case 0x05C4: return L"DualShock 4";
        case 0x09CC: return L"DualShock 4 (2nd gen)";
        case 0x0BA0: return L"DualShock 4 wireless adaptor";
        case 0x0CE6: return L"DualSense";
        case 0x0DF2: return L"DualSense Edge";
        default: return nullptr;
    }
}

// The first Sony pad whose HID interface opens for reading and reports like a game pad.
bool openPad(Pad& out) {
    GUID hid;
    HidD_GetHidGuid(&hid);
    HDEVINFO set = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    SP_DEVICE_INTERFACE_DATA ifd = {};
    ifd.cbSize = sizeof(ifd);
    for (DWORD i = 0; !found && SetupDiEnumDeviceInterfaces(set, nullptr, &hid, i, &ifd); i++) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (need < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        std::vector<BYTE> buf(need);
        auto* det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
        std::wstring path = det->DevicePath;
        for (auto& c : path) c = static_cast<wchar_t>(towlower(c));
        // USB: vid_054c&pid_09cc; Bluetooth: ..._vid&0002054c_pid&09cc
        if (path.find(L"054c") == std::wstring::npos) continue;
        int pid = 0;
        const size_t p = path.find(L"pid_"), pb = path.find(L"pid&");
        if (p != std::wstring::npos) pid = static_cast<int>(wcstol(path.c_str() + p + 4, nullptr, 16));
        else if (pb != std::wstring::npos) pid = static_cast<int>(wcstol(path.c_str() + pb + 4, nullptr, 16));
        const wchar_t* name = padName(pid);
        if (!name) continue;
        // read only: no output or feature reports are ever sent, the pad stays the game's
        HANDLE h = CreateFileW(det->DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        PHIDP_PREPARSED_DATA pp = nullptr;
        HIDP_CAPS caps = {};
        const bool ok = HidD_GetPreparsedData(h, &pp) && HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS;
        if (pp) HidD_FreePreparsedData(pp);
        // usage page 1, usage 5: a game pad (the pad's other interfaces, such as its audio controls, are not)
        if (!ok || caps.UsagePage != 1 || caps.Usage != 5 || caps.InputReportByteLength < 10) {
            CloseHandle(h);
            continue;
        }
        out.h = h;
        out.pid = pid;
        out.reportLen = caps.InputReportByteLength;
        snprintf(g_name, sizeof(g_name), "%ls, %s", name, path.find(L"usb") != std::wstring::npos || p != std::wstring::npos ? "USB" : "Bluetooth");
        found = true;
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

// The d-pad's hat from an input report: 0 up, then clockwise in eighths, 8 released. -1: not a report we know.
int hatOf(const Pad& pad, const BYTE* r, DWORD n) {
    const bool sense = pad.pid == 0x0CE6 || pad.pid == 0x0DF2;
    if (sense) {
        if (r[0] == 0x01 && n >= 60) return r[8] & 0x0F;   // USB
        if (r[0] == 0x31 && n >= 60) return r[9] & 0x0F;   // Bluetooth, full report
        if (r[0] == 0x01 && n >= 10) return r[5] & 0x0F;   // Bluetooth, simple report
        return -1;
    }
    if (r[0] == 0x01 && n >= 10) return r[5] & 0x0F;       // USB, and Bluetooth's simple report
    if (r[0] == 0x11 && n >= 12) return r[7] & 0x0F;       // Bluetooth, full report
    return -1;
}

// The sticks, triggers and buttons of the same report (see hatOf for the layouts).
bool rawOf(const Pad& pad, const BYTE* r, DWORD n, unsigned& raw, unsigned& buttons) {
    const bool sense = pad.pid == 0x0CE6 || pad.pid == 0x0DF2;
    int lx, ly, l2, r2, b0, b1;
    if (sense && r[0] == 0x01 && n >= 60) lx = r[1], ly = r[2], l2 = r[5], r2 = r[6], b0 = r[8], b1 = r[9];
    else if (sense && r[0] == 0x31 && n >= 60) lx = r[2], ly = r[3], l2 = r[6], r2 = r[7], b0 = r[9], b1 = r[10];
    else if (r[0] == 0x01 && n >= 10) lx = r[1], ly = r[2], l2 = r[8], r2 = r[9], b0 = r[5], b1 = r[6];
    else if (!sense && r[0] == 0x11 && n >= 12) lx = r[3], ly = r[4], l2 = r[10], r2 = r[11], b0 = r[7], b1 = r[8];
    else return false;
    raw = static_cast<unsigned>(lx) | static_cast<unsigned>(ly) << 8 | static_cast<unsigned>(l2) << 16 | static_cast<unsigned>(r2) << 24;
    buttons = (b0 & 0x10 ? Square : 0) | (b0 & 0x20 ? Cross : 0) | (b0 & 0x40 ? Circle : 0) | (b0 & 0x80 ? Triangle : 0) | (b1 & 0x01 ? L1 : 0) |
              (b1 & 0x02 ? R1 : 0) | (b1 & 0x40 ? L3 : 0) | (b1 & 0x80 ? R3 : 0) | (b1 & 0x10 ? Share : 0) | (b1 & 0x20 ? Options : 0);
    return true;
}

// buttons and hat in XInput's bits
unsigned toXinput(unsigned b, int h) {
    unsigned m = (b & Cross ? 0x1000u : 0) | (b & Circle ? 0x2000u : 0) | (b & Square ? 0x4000u : 0) | (b & Triangle ? 0x8000u : 0) | (b & L1 ? 0x0100u : 0) |
                 (b & R1 ? 0x0200u : 0) | (b & L3 ? 0x0040u : 0) | (b & R3 ? 0x0080u : 0) | (b & Share ? 0x0020u : 0) | (b & Options ? 0x0010u : 0);
    if (h == 7 || h == 0 || h == 1) m |= 0x0001;
    if (h >= 1 && h <= 3) m |= 0x0008;
    if (h >= 3 && h <= 5) m |= 0x0002;
    if (h >= 5 && h <= 7) m |= 0x0004;
    return m;
}
std::atomic<unsigned> g_x{0}, g_went{0};

// One report of the pad, taken in. (A test's made-up report goes this way as well: the very way of the player's fingers.)
void report(const Pad& pad, const BYTE* r, DWORD got, int& prev) {
    const int hat = hatOf(pad, r, got);
    if (hat < 0) return;
    unsigned raw = 0, buttons = 0;
    if (rawOf(pad, r, got, raw, buttons)) {
        g_raw = raw;
        g_buttons = buttons;
        const bool sense = pad.pid == 0x0CE6 || pad.pid == 0x0DF2;
        const int at = (sense && r[0] == 0x31) ? 4 : (!sense && r[0] == 0x11) ? 5 : 3;  // right after the left stick
        g_right = static_cast<unsigned>(r[at]) | static_cast<unsigned>(r[at + 1]) << 8;
        g_rawMs = GetTickCount64();
    }
    g_reports++;
    g_hat = hat;
    const unsigned x = toXinput(buttons, hat);
    g_went |= x & ~g_x.exchange(x);
    if (hat != prev) {
        // a direction goes down when the hat enters it (diagonals count for both of their directions)
        const auto has = [](int h, int dir) {  // dir 0 up, 1 right, 2 down, 3 left
            if (h > 7) return false;
            const int c = dir * 2;
            return h == c || h == (c + 1) % 8 || h == (c + 7) % 8;
        };
        for (int d = 0; d < 4; d++)
            if (has(hat, d) && !has(prev, d)) g_presses[d]++;
        prev = hat;
    }
}

void run() {
    Pad pad;
    OVERLAPPED ov = {};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<BYTE> buf(1024);
    int prev = 8;
    bool said = false;
    while (g_run) {
        if (pad.h == INVALID_HANDLE_VALUE) {
            if (!openPad(pad)) {
                if (!said) said = true, log("hidpad: no PlayStation pad found (looked for again every 2 s)");
                g_connected = false;
                if (WaitForSingleObject(g_stopEvent, 2000) == WAIT_OBJECT_0) break;
                continue;
            }
            g_connected = true;
            prev = 8;
            said = false;
            log("hidpad: reading the d-pad of %s (read only, %d byte reports)", g_name, pad.reportLen);
        }
        ResetEvent(ov.hEvent);
        DWORD got = 0;
        BOOL ok = ReadFile(pad.h, buf.data(), static_cast<DWORD>(std::min<size_t>(buf.size(), static_cast<size_t>(pad.reportLen))), &got, &ov);
        if (!ok && GetLastError() == ERROR_IO_PENDING) {
            HANDLE hs[2] = {ov.hEvent, g_stopEvent};
            const DWORD w = WaitForMultipleObjects(2, hs, FALSE, 3000);
            if (w == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(pad.h, &ov, &got, FALSE);
            } else {
                CancelIoEx(pad.h, &ov);
                GetOverlappedResult(pad.h, &ov, &got, TRUE);
                if (w == WAIT_OBJECT_0 + 1) break;
                continue;  // nothing for 3 s (a pad that sleeps): ask again
            }
        }
        if (!ok) {  // unplugged
            log("hidpad: %s is gone (error %lu)", g_name, GetLastError());
            CloseHandle(pad.h);
            pad.h = INVALID_HANDLE_VALUE;
            g_connected = false;
            g_hat = 8;
            if (WaitForSingleObject(g_stopEvent, 1000) == WAIT_OBJECT_0) break;
            continue;
        }
        if (g_fed && GetTickCount64() - g_fed.load() < 300) continue;  // (a test plays the pad: the real one lies there and says so 250 times a second)
        report(pad, buf.data(), got, prev);
    }
    if (pad.h != INVALID_HANDLE_VALUE) CloseHandle(pad.h);
    CloseHandle(ov.hEvent);
    g_connected = false;
}
}  // namespace

void start() {
    if (g_run.exchange(true)) return;
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = std::thread(run);
}
void stop() {
    if (!g_run.exchange(false)) return;
    SetEvent(g_stopEvent);
    if (g_thread.joinable()) g_thread.join();
    CloseHandle(g_stopEvent);
    g_stopEvent = nullptr;
}
void feed(const unsigned char* r, int n) {
    static int prev = 8;
    Pad ds4;
    ds4.pid = 0x09CC;
    g_fed = GetTickCount64();
    report(ds4, r, static_cast<DWORD>(n), prev);
}
bool connected() { return g_connected; }
int take(int dir) { return dir >= 0 && dir < 4 ? g_presses[dir].exchange(0) : 0; }
int reports() { return g_reports; }
int hat() { return g_hat; }
const char* name() { return g_name; }
unsigned xinput() { return g_x; }
unsigned takeWent() { return g_went.exchange(0); }
bool right(float& x, float& y) {
    if ((!g_connected && GetTickCount64() - g_fed.load() > 250) || GetTickCount64() - g_rawMs.load() > 250) return false;
    const unsigned r = g_right;
    x = (static_cast<int>(r & 0xFF) - 128) / 127.f, y = -(static_cast<int>(r >> 8 & 0xFF) - 128) / 127.f;
    return true;
}
bool state(float& lx, float& ly, float& l2, float& r2, unsigned& buttons) {
    if ((!g_connected && GetTickCount64() - g_fed.load() > 250) || GetTickCount64() - g_rawMs.load() > 250) return false;
    const unsigned raw = g_raw;
    lx = (static_cast<int>(raw & 0xFF) - 128) / 127.f;
    ly = -(static_cast<int>(raw >> 8 & 0xFF) - 128) / 127.f;
    l2 = (raw >> 16 & 0xFF) / 255.f;
    r2 = (raw >> 24 & 0xFF) / 255.f;
    if (lx < -1.f) lx = -1.f;
    if (ly > 1.f) ly = 1.f;
    buttons = g_buttons;
    return true;
}
}  // namespace sf::hidpad
