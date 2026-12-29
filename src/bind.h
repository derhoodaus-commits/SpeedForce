// SpeedForce - which buttons and keys do what (1.0.0). Every action of the mod has one place on the pad (a button, or up
// to three held together, the triggers among them) and one on the keyboard (a key or mouse button, alone or with another
// one held). The INI's [controls] section holds them, the settings menu changes them.
//
// The pad is read from every way it may come: the pad itself (a PlayStation pad over HID), ViceHook's pad state (Xbox pads),
// and the game's own controls. The last one is the only way when VODKA alone can open the pad, and it was missing here
// before: the menu saw no button at all then, and no button could be set.
#pragma once
#include <string>
#include "common.h"
#include "main.h"

namespace sf::bind {
enum Act {
    Transform, Level, Slow, Vibrate, Boost, Punch, Vibe, Combo, Bolt, Knife, Fist, Wheel, WallJump, Slide, Brake, Menu, Reload, Debug,
    kActs, kNone = -1
};
// the pad's buttons as XInput has them, and the two triggers above them
constexpr uint32_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kStart = 0x0010, kBack = 0x0020, kL3 = 0x0040, kR3 = 0x0080, kLB = 0x0100,
                   kRB = 0x0200, kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000, kLT = 0x10000, kRT = 0x20000;
struct Keys {
    int hold = 0, key = 0;  // virtual-key codes, mouse buttons included; 0: none
};
struct Binding {
    uint32_t pad = 0;
    Keys keys;
};

void load();                                        // [controls], from loadConfig
const Binding& of(Act a);
const wchar_t* iniName(Act a);                      // "punch": [controls] punch_pad and punch_key
Act find(const wchar_t* iniKey, bool& pad);         // from "punch_pad"
bool parsePad(const std::wstring& s, uint32_t& mask);
bool parseKeys(const std::wstring& s, Keys& k);
std::wstring padText(uint32_t mask);                // as the INI spells it
std::wstring keysText(const Keys& k);
// Another action the same buttons (or keys) would set off as well; kNone when there is none. Pairs that are told apart by
// how they are pressed (once or twice, only in the weapon wheel, only on a wall) do not count.
Act clash(Act a, uint32_t pad);
Act clash(Act a, const Keys& k);

// Script thread, once a tick before anything asks: reads the pad. BLOCKED: the menu has the buttons, no press counts.
void tick(double t, const VhPad& pad, bool havePad);
void testLog(bool on);  // tests: every change of the buttons goes into the log
void drop();                                        // forget the presses of this tick (the menu took them)
void onKey(int vk, bool down, bool repeat);         // from the keyboard handler (pad buttons as VK_GAMEPAD_* too)
void onMouse(int vk);                               // from the mouse hook's thread: a button went down
uint32_t down();                                    // every pad button that is down now
uint32_t went();                                    // ... and that went down since the last tick
float lt();
float rt();
void leftStick(float& x, float& y);                 // right + and up +, from whichever way the pad comes
bool rightStick(float& x, float& y);
const char* source();                               // for the log
int way();                                          // 0 no pad, 1 ViceHook's pad state, 2 the pad itself (HID), 3 the game's controls
bool blind();                                       // the game's controls can't be read while they are kept from it
int presses(Act a);                                 // how often it was pressed since the last tick, pad and keyboard
int padPresses(Act a);
int keyPresses(Act a);
bool held(Act a);
bool padHeld(Act a);
bool keysHeld(Act a);
// While Flash runs, a button that belongs to one of the mod's actions does not do the game's thing as well.
void keepFromGame(Act a);
void blockKeys(Act a);                              // the same for its key
int lastKeyDown(double& at);                        // the key or mouse button that went down last (the menu's asking)
}  // namespace sf::bind
