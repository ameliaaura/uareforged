#ifndef UA_JOIN_LINK_H
#define UA_JOIN_LINK_H

#include <string>

// Join links: "uareforged://join/<invite code>". The site's join page (uareforged.pages.dev/join#<code>) offers this
// link; the system starts the game with it when the player clicks it (Windows Setup.exe, the Mac app and the Linux
// menu entry register the uareforged scheme). The link comes from the web, so it is hostile input:
//   - the system hands it over as the one argument after "-joinlink", always the last two arguments of the start
//     (Windows: "UA Reforged.exe" -joinlink "%1"; Linux: Exec=... -joinlink %u; Mac: the link helper starts the app
//     with these two arguments). Nothing from the marker on is ever read as an option: Capture cuts it off, and a link
//     that arrives as more than one argument (a quote or space broke out) is refused whole.
//   - the link itself: at most kMaxLink characters, only letters, digits, ':', '/' and '-' (no '%', quotes, spaces,
//     backslashes or anything outside ASCII), the scheme and "//join/" exactly (any case), then one invite code that
//     src/invite_code.h reads as valid (its checksum right, an address a guest can use); one '/' may follow it.
//   - the code is kept for the co-op page only (Pending / Take). Nothing joins from a link without the player saying
//     yes on screen, and the code is never written to a log (it holds the host's address and the game's join key).
// No dependencies but src/invite_code.h (tests/join_link_test.cpp).
namespace JoinLink
{

constexpr const char *kScheme = "uareforged";
constexpr const char *kMarker = "-joinlink";
constexpr size_t kMaxLink = 128;   // the longest code (62 characters) with the scheme and room to spare

enum Result
{
    NONE = 0,     // no link in the start
    OK,           // a valid invite code is pending
    BAD_LINK,     // not a join link of ours (scheme, form, characters, length)
    BAD_CODE,     // a join link whose code is damaged (a symbol wrong, missing or extra)
    NEWER,        // a valid code of a kind this version does not know: the player needs a newer version
    NO_ADDRESS,   // a valid code whose address cannot be used
    SPLIT,        // the link came as more than one argument: refused whole
};

// a link as one argument: OK with `code` set to the code in its usual written form (upper case, grouped by four)
Result Parse(const std::string &link, std::string *code);

// main(): looks for kMarker in the start's arguments. Returns how many arguments come before it (argc when there is
// none): the caller hands only those on as options. The link after the marker is judged by Parse and kept when OK.
int Capture(int argc, char **argv);

Result Last();          // what Capture found (NONE before it ran)
bool Pending();         // a valid code waits for the co-op page
std::string Take();     // the pending code ("" when none); it is no longer pending afterwards

// A restart of the game (src/app_restart.h, "RESTART NOW") keeps the link's state, whichever way it starts again:
//   - still unanswered: the link goes on to the new start (RestartLink: the argument after the marker; the direct
//     restart on Mac and Linux adds it back, Windows and the launchers pass the original arguments again);
//   - answered (JOIN or BACK: Take ran): the new start must not ask again. The direct Windows restart cuts the marker
//     off its command line; the launchers start the engine again with the original arguments (exit code 85), so the
//     old start leaves a note (RestartNote, written as ENV/joinlink_restart.txt) that the new start reads once
//     (DropAfterRestart): the same code within kNoteSecs is dropped there. The note holds a fingerprint of the code,
//     never the code.
constexpr unsigned kNoteSecs = 600;
std::string RestartLink();                         // the link argument to start again with ("" when none is pending)
bool StartHadLink();                               // the start had the marker (a link, refused or not)
std::string RestartNote(unsigned long nowSecs);    // "" when nothing was answered in this run
bool DropAfterRestart(const std::string &note, unsigned long nowSecs); // true: the pending link was answered before
unsigned Fingerprint(const std::string &code);

// what a log line may say about a result (never the code)
const char *LogText(Result r);

// test builds: forget everything Capture kept
void ResetForTest();

}

#endif
