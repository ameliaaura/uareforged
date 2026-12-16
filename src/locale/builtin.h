#ifndef LOCALE_BUILTIN_H
#define LOCALE_BUILTIN_H

#include <cstddef>
#include <inttypes.h>
#include <string>

// Built-in translations of the texts this port added (Options pages, keys, Send Feedback, the stick page,
// the beginner tips ...). The 1998 language files (LOCALE/<language>.lng) are the player's own copy and are
// not shipped with the port, so they have no slot for these texts; without a table here every language
// shows them in English. The player's .lng still wins: a text it has for an id is shown instead.
// No SDL or game dependencies (unit tested: tests/locale_builtin_test.cpp).
namespace Locale {
namespace Builtin {

enum Lang
{
    LANG_NONE = 0,  // English, or a language without a table: the built-in English text
    LANG_GERMAN,
    LANG_FRENCH,
    LANG_RUSSIAN,
    LANG_JAPANESE,
    LANG_COUNT
};
// (the count under another name: Windows headers define LANG_GERMAN, LANG_FRENCH ... as macros, so a file that
// includes them after this one uses only this)
constexpr int kLangCount = LANG_COUNT;

struct Entry
{
    int32_t id;         // the .lng id (block base + index, e.g. LBL_ADVANCED + ADV_KEYASK_TITLE)
    const char *text;   // UTF-8, like the .lng files
};

// What a loaded catalogue is, decided once per load (Text::LngFileLoad) and used for every lookup and for
// Text::English():
//   ID_ENGLISH      English (English.lng, or a neutral name such as LANGUAGE.lng with "Yes" / "No")
//   ID_TABLE        one of the four languages with a built-in table (lang says which)
//   ID_UNSUPPORTED  any other language (Dutch.lng, Swedish.lng, LANGUAGE.lng with "Ja" / "Nee" ...): no
//                   built-in texts (English fallback), and it keeps its own 1998 wordings like before
enum Identity
{
    ID_ENGLISH = 0,
    ID_TABLE,
    ID_UNSUPPORTED
};

struct Catalogue
{
    Identity id = ID_ENGLISH;
    Lang lang = LANG_NONE;  // set for ID_TABLE only
};

// From the .lng file name (without ".lng") and the catalogue's own texts for id 0 and 1 ("Yes", "No"). A file
// named after a language is that language; English.lng is English even with other words for Yes / No; a neutral
// name (LANGUAGE, default, empty) is identified by the Yes / No pair of the four 1998 translations or English;
// anything else is an unsupported language.
Catalogue Identify(const std::string &name, const std::string &yes, const std::string &no);

// The table of a language (nullptr and 0 for LANG_NONE).
const Entry *Table(Lang lang, size_t *count);

// "de", "fr", "ru", "ja", "" (logs, tests).
const char *Code(Lang lang);

extern const Entry kGerman[];
extern const size_t kGermanCount;
extern const Entry kFrench[];
extern const size_t kFrenchCount;
extern const Entry kRussian[];
extern const size_t kRussianCount;
extern const Entry kJapanese[];
extern const size_t kJapaneseCount;

}
}

#endif
