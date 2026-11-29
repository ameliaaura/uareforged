#ifndef KEYS_ANSWER_H_INCLUDED
#define KEYS_ANSWER_H_INCLUDED

// The answer to the title's keys question (src/keys_ask.h), kept in a file of its own: SAVE/<profile>/keysask.txt.
// No other file holds it, so no older version can lose it: builds before 0.8.6 never open the file, and the beginner
// tips' tips.txt (which older 0.8.6 builds rewrite with only the lines they know) does not carry it. The same way the
// resolution question keeps its answer in resfit.txt. A deleted profile takes it along; a copied profile keeps it.
// "keys = imported" is written by Import saves (src/save_import.cpp): an imported profile is never asked. A copied
// file that holds no answer (missing, empty, damaged, or "pending") is replaced by "keys = imported" there.
// Answered: KEPT_1998 / MODERN / IMPORTED. NONE and PENDING are not answers.

// Header only, no game headers (tests/keys_ask_test.cpp, tests/save_import_test.cpp).

#include <cctype>
#include <string>

namespace KeysAnswer
{
static const char kFile[] = "keysask.txt";

enum Value
{
    NONE = 0,       // no file, or nothing this version knows in it
    KEPT_1998,      // "keys = 1998": the 1998 keys were kept
    MODERN,         // "keys = wasd": the modern (WASD) layout was chosen and saved
    IMPORTED,       // "keys = imported": the profile came in through Import saves
    PENDING,        // "keys = pending": found to be a true new player's profile; asked until answered (progress made
                    // meanwhile, e.g. Training 1 started before the first-start benchmark, does not cancel it)
};

inline Value Parse(const std::string &text)
{
    Value v = NONE;
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t nl = text.find('\n', at);
        std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        at = nl == std::string::npos ? text.size() : nl + 1;
        const size_t sc = line.find(';');
        if ( sc != std::string::npos )
            line.erase(sc);
        std::string s;
        for (char c : line)
            if ( !isspace((unsigned char)c) )
                s += (char)tolower((unsigned char)c);
        if ( s == "keys=1998" )
            v = KEPT_1998;
        else if ( s == "keys=wasd" )
            v = MODERN;
        else if ( s == "keys=imported" )
            v = IMPORTED;
        else if ( s == "keys=pending" )
            v = PENDING;
    }
    return v;
}

inline bool IsAnswer(Value v)
{
    return v == KEPT_1998 || v == MODERN || v == IMPORTED;
}

inline std::string Serialize(Value v)
{
    const char *k = v == MODERN ? "wasd" : (v == IMPORTED ? "imported" : (v == PENDING ? "pending" : "1998"));
    return std::string("; the keys question on the title (1998 keys or the modern WASD layout): asked once\nkeys = ") + k + "\n";
}
}

#endif
