// SpeedForce - the settings menu in the game.
//
// A panel in the overlay (gfx.cpp draws it), worked with the pad, the keyboard or the mouse. Every entry is one value of
// SpeedForce.ini: a change is written into the file at once (its comment stays) and the configuration is read anew, so
// it takes effect in the same moment. The entries come from tools/gen_menu.py (src/menu_items.inc), with the defaults
// of the INI the mod ships with.
//
// While it is open the figure is not controlled: the keyboard and the pad's d-pad, A and B are kept from the game
// (ViceHook's blockGameInput), the game's own controls are disabled frame by frame, and main.cpp gives the speed mode
// an empty input.
#pragma once
#include <string>
#include <string>
#include "common.h"
#include "main.h"

namespace sf::menu {
bool isOpen();
bool blocking();  // open, or closed a moment ago: the keys that closed it are still down
// From the keyboard handler: true when the menu took the key (it is then nobody else's).
bool onKey(DWORD key, bool wasDown, bool isUp);
// Every script tick, after bind::tick. Returns true while the menu is open.
bool tick(double t);
std::wstring buttonsOf(int act);  // "D-pad \u2192 / Right mouse" of a bind::Act, as the menu writes them
std::string buttonsUtf8(int act);     // the same for ViceHook's messages
bool range(const wchar_t* sec, const wchar_t* key, float& lo, float& hi);  // the slider's ends, for whoever reads the INI
void close();
void mouse(WPARAM w, LPARAM l);  // from the low-level mouse hook (its own thread): only counts
void onUnload();
// tests: "menu open|close|up|down|left|right|ok|back|next|prev|def|state", "menucat N", "menurow N", "menukey VK",
// "menupad MASK", "menumove X Y"
bool testCommand(const std::string& cmd, const char* word, const float* a, int n);
}  // namespace sf::menu
namespace sf::app {
void applyIni();  // main.cpp: the INI read anew and put to work, as Ctrl+PageUp does
}  // namespace sf::app
