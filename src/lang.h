// SpeedForce - the language of everything the mod writes on the screen (1.0.0). English stands in the code; a file
// SpeedForce\lang\<name>.txt (UTF-8, "key = text") says it in another language. A key the file doesn't have stays English.
#pragma once
#include <string>
#include <vector>

namespace sf::lang {
void load(const wchar_t* name);                          // "en", "de", ... ([general] language)
const wchar_t* w(const char* key, const wchar_t* en);    // stays valid until the plugin goes
const char* a(const char* key, const char* en);          // the same in UTF-8, for ViceHook's own messages
// (both: a text whose % places differ from the English one is not used, so a slip in a file can't crash the game)
#ifdef SF_PREVIEW
inline bool comma() { return false; }
#else
bool comma();                                            // "7,5" instead of "7.5"
#endif
struct Lang {
    std::wstring name, title;                            // "de", "Deutsch"
};
const std::vector<Lang>& all();                          // the files there are, English first
bool dump(const std::wstring& path);                     // every text asked for until now, as a file (tests)
}  // namespace sf::lang
#ifdef SF_PREVIEW  // (tools\preview.cpp draws without the mod around it)
#define TR(key, en) ::sf::lang::w(key, L##en)  // (its own w(): SF_LANG=file)
#define TRA(key, en) en
#else
#define TR(key, en) ::sf::lang::w(key, L##en)
#define TRA(key, en) ::sf::lang::a(key, en)
#endif
